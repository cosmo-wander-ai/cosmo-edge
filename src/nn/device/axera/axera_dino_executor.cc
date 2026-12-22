#ifdef COSMO_NN_USE_AXERA_BACKEND

#include "nn/device/axera/axera_dino_executor.h"

#include <ax_engine_api.h>
#include <ax_sys_api.h>

#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace cosmo::nn::axera::dino {
namespace {
    using Shape = std::vector<int>;

    void Check(int rc, const std::string& where) {
        if (rc != 0)
            throw std::runtime_error(where + " failed with AX error " + std::to_string(rc));
    }

    struct Spec {
        std::string name;
        Shape shape;
        AX_ENGINE_DATA_TYPE_T type;
        AX_U32 bytes;

        explicit Spec(const AX_ENGINE_IOMETA_T& m) : type(m.eDataType), bytes(m.nSize) {
            if (!m.pName || !*m.pName || !m.pShape || !m.nShapeSize || m.nShapeSize > 8)
                throw std::runtime_error("Invalid AX DINO tensor metadata");
            name = m.pName;
            shape.assign(m.pShape, m.pShape + m.nShapeSize);
            unsigned width = type == AX_ENGINE_DT_UINT8 ? 1 : 4;
            if (type != AX_ENGINE_DT_UINT8 && type != AX_ENGINE_DT_SINT32 && type != AX_ENGINE_DT_FLOAT32)
                throw std::runtime_error("Unsupported AX DINO tensor type: " + name);
            std::size_t count = 1;
            for (std::size_t j = shape.size(); j > 0; --j) {
                int dim = shape[j - 1];
                if (dim <= 0 || (m.pStride && static_cast<std::size_t>(m.pStride[j - 1]) != count) ||
                    count > bytes / static_cast<unsigned>(dim))
                    throw std::runtime_error("Expected dense AX DINO tensor: " + name);
                count *= dim;
            }
            if (count * width != bytes)
                throw std::runtime_error("Unexpected AX DINO tensor size: " + name);
        }

        bool IsPrefixOf(const Spec& full) const {
            if (type != full.type || bytes > full.bytes)
                return false;
            if (shape == full.shape)
                return true;
            // BERT may run the full 256-token sequence while the cross-modal graph
            // consumes a contiguous prefix. The attention matrices require packing.
            if (name == "text_features")
                return full.shape == Shape{1, kTokens, kTokens} && shape.size() == 3 && shape[0] == 1 &&
                       shape[2] == kTokens;
            return name == "position_ids" && full.shape == Shape{1, kTokens} && shape.size() == 2 &&
                   shape[0] == 1;
        }
    };

    struct Tensor {
        Spec spec;
        AX_ENGINE_IO_BUFFER_T buffer{};
        explicit Tensor(const Spec& s) : spec(s) {
            buffer.nSize = s.bytes;
            Check(AX_SYS_MemAllocCached(&buffer.phyAddr, &buffer.pVirAddr, buffer.nSize, 128,
                                        reinterpret_cast<const AX_S8*>("dino")),
                  "DINO buffer " + s.name);
            if (!buffer.pVirAddr)
                throw std::runtime_error("Cannot map AX DINO tensor " + s.name);
        }
        ~Tensor() {
            if (buffer.pVirAddr)
                AX_SYS_MemFree(buffer.phyAddr, buffer.pVirAddr);
        }
        Tensor(const Tensor&)            = delete;
        Tensor& operator=(const Tensor&) = delete;

        void Upload(const void* source) {
            if (spec.type == AX_ENGINE_DT_UINT8) {
                const int side = spec.shape.back();
                PackMask(static_cast<const float*>(source), static_cast<std::uint8_t*>(buffer.pVirAddr),
                         spec.shape.size() == 3 ? side : 1, side);
            } else {
                std::memcpy(buffer.pVirAddr, source, spec.bytes);
            }
            Check(AX_SYS_MflushCache(buffer.phyAddr, buffer.pVirAddr, spec.bytes), "DINO input " + spec.name);
        }
        void Download(void* dest) const {
            Check(AX_SYS_MinvalidateCache(buffer.phyAddr, buffer.pVirAddr, spec.bytes),
                  "DINO output " + spec.name);
            std::memcpy(dest, buffer.pVirAddr, spec.bytes);
        }
    };

    struct Stage {
        std::string name;
        std::vector<char> bytes;
        AX_ENGINE_HANDLE handle{};
        std::vector<AX_ENGINE_IO_BUFFER_T> inputs, outputs;

        Stage(std::string label, std::vector<char> data) : name(std::move(label)), bytes(std::move(data)) {}
        Stage(const Stage&)            = delete;
        Stage& operator=(const Stage&) = delete;
        ~Stage() {
            if (handle)
                AX_ENGINE_DestroyHandle(handle);
        }
        AX_ENGINE_IO_INFO_T& Load() {
            if (bytes.empty() || bytes.size() > std::numeric_limits<AX_U32>::max())
                throw std::runtime_error("Invalid AX DINO model length: " + name);
            Check(AX_ENGINE_CreateHandle(&handle, bytes.data(), static_cast<AX_U32>(bytes.size())),
                  name + " handle");
            Check(AX_ENGINE_CreateContext(handle), name + " context");
            AX_ENGINE_IO_INFO_T* info = nullptr;
            Check(AX_ENGINE_GetIOInfo(handle, &info), name + " metadata");
            if (!info || !info->nInputSize || !info->nOutputSize || !info->pInputs || !info->pOutputs)
                throw std::runtime_error("Missing AX DINO metadata: " + name);
            return *info;
        }
        void Run() {
            AX_ENGINE_IO_T io{};
            io.pInputs     = inputs.data();
            io.nInputSize  = static_cast<AX_U32>(inputs.size());
            io.pOutputs    = outputs.data();
            io.nOutputSize = static_cast<AX_U32>(outputs.size());
            Check(AX_ENGINE_RunSync(handle, &io), name);
        }
    };
}  // namespace

struct Executor::Impl {
    std::map<std::string, Tensor> tensors;
    std::vector<std::unique_ptr<Stage>> stages;
    std::array<Tensor*, 8> sources{};
    Tensor *logits{}, *boxes{};
    int limit = 0;
    PromptKey saved;

    bool EncodeText(const Inputs& inputs) {
        if (saved.Matches(inputs))
            return false;
        saved.Invalidate();
        for (const auto index : {1, 3, 4, 5})
            sources[index]->Upload(inputs[index]);
        stages.front()->Run();
        saved.Save(inputs);
        return true;
    }

    void SetLimit(int n) {
        if (n <= 2 || n > kTokens || (limit && n != limit))
            throw std::runtime_error("Inconsistent AX DINO text length");
        limit = n;
    }

    AX_ENGINE_IO_BUFFER_T Bind(const Spec& spec) {
        auto found = tensors.find(spec.name);
        if (found == tensors.end()) {
            auto input = std::find_if(kInputs.begin(), kInputs.end(),
                                      [&](const Input& x) { return spec.name == x.name; });
            if (input == kInputs.end())
                throw std::runtime_error("Missing AX DINO producer: " + spec.name);
            Shape shape     = input->shape;
            const bool mask = spec.name == "attention_mask" || spec.name == "text_self_attention_masks" ||
                              spec.name == "text_token_mask";
            if (mask && spec.name != "attention_mask") {
                SetLimit(spec.shape.back());
                shape[1] = limit;
                if (shape.size() == 3)
                    shape[2] = limit;
            }
            auto type =
                mask ? AX_ENGINE_DT_UINT8 : (input->integer ? AX_ENGINE_DT_SINT32 : AX_ENGINE_DT_FLOAT32);
            if (spec.type != type || shape != spec.shape)
                throw std::runtime_error("Unexpected AX DINO source: " + spec.name);
            found = tensors.try_emplace(spec.name, spec).first;
            sources[static_cast<std::size_t>(input - kInputs.begin())] = &found->second;
        }
        if (!spec.IsPrefixOf(found->second.spec))
            throw std::runtime_error("Mismatched AX DINO edge: " + spec.name);
        if (spec.name == "text_features" || (spec.name == "position_ids" && !stages.empty()))
            SetLimit(spec.shape[1]);
        // All intermediate edges, including the image feature pyramid, are
        // physical aliases. No CPU reads, reallocation or cache flush here.
        auto io  = found->second.buffer;
        io.nSize = spec.bytes;
        return io;
    }
};

Executor::Executor() : impl_(std::make_unique<Impl>()) {}
Executor::~Executor() = default;

void Executor::Append(const std::string& stage, std::vector<char> model) {
    auto part        = std::make_unique<Stage>(stage, std::move(model));
    const auto& info = part->Load();
    std::set<std::string> names;
    for (AX_U32 i = 0; i < info.nInputSize; ++i) {
        const Spec s(info.pInputs[i]);
        if (!names.insert(s.name).second)
            throw std::runtime_error("Duplicate AX DINO input: " + s.name);
        part->inputs.push_back(impl_->Bind(s));
    }
    for (AX_U32 i = 0; i < info.nOutputSize; ++i) {
        const Spec out(info.pOutputs[i]);
        if (std::any_of(kInputs.begin(), kInputs.end(), [&](const Input& x) { return out.name == x.name; }))
            throw std::runtime_error("AX DINO stage overwrites an input: " + out.name);
        auto [it, inserted] = impl_->tensors.try_emplace(out.name, out);
        if (!inserted)
            throw std::runtime_error("Duplicate AX DINO producer: " + out.name);
        part->outputs.push_back(it->second.buffer);
    }
    if (impl_->stages.empty()) {
        auto text = impl_->tensors.find("text_features");
        if (names != std::set<std::string>{"position_ids", "input_ids", "token_type_ids", "attention_mask"} ||
            info.nOutputSize != 1 || text == impl_->tensors.end() ||
            text->second.spec.type != AX_ENGINE_DT_FLOAT32 ||
            text->second.spec.shape != Shape{1, kTokens, kTokens})
            throw std::runtime_error("AX DINO requires the BERT stage first");
    }
    impl_->stages.push_back(std::move(part));
}

int Executor::Finalize() {
    auto& x = *impl_;
    // Proposals are constant for 800x800 and may be folded at conversion.
    if (!x.limit || std::find(x.sources.begin(), x.sources.end() - 1, nullptr) != x.sources.end() - 1)
        throw std::runtime_error("Incomplete AX DINO inputs");
    x.logits = &x.tensors.at("logits");
    x.boxes  = &x.tensors.at("boxes");
    if (x.logits->spec.type != AX_ENGINE_DT_FLOAT32 || x.boxes->spec.type != AX_ENGINE_DT_FLOAT32 ||
        x.logits->spec.shape != Shape{1, kQueries, x.limit} || x.boxes->spec.shape != Shape{1, kQueries, 4})
        throw std::runtime_error("Unexpected AX DINO outputs");
    return x.limit;
}

void Executor::Run(const Inputs& inputs, float* logits, float* boxes) {
    auto& x = *impl_;
    if (!x.logits || !x.boxes || !FitsPrompt(static_cast<const float*>(inputs[6]), x.limit))
        throw std::runtime_error("AX DINO prompt exceeds the compiled token budget");
    x.EncodeText(inputs);
    for (const auto i : {0, 2, 6, 7}) {
        if (!x.sources[i])
            continue;
        x.sources[i]->Upload(inputs[i]);
    }
    for (std::size_t i = 1; i < x.stages.size(); ++i)
        x.stages[i]->Run();
    x.logits->Download(logits);
    x.boxes->Download(boxes);
}

}  // namespace cosmo::nn::axera::dino
#endif
