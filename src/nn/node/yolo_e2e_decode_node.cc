#include "nn/node/yolo_e2e_decode_node.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "nn/node/node_type_utils.h"
#include "nn/utils/dims_vector_utils.h"
#include "nn/utils/op.h"
#include "nn/utils/person_attribute_layout.h"
#include "nn/utils/yolo26_output_layout.h"
#include "nn/utils/yolo26_raw_postprocess.h"
#include "util/Log.h"

namespace cosmo::nn {
namespace {

    // Match the ONNX TopK tie rule (lower original index first). Attribute
    // models rank whole rows once. A dense two-class one-to-one detector ranks
    // anchors by their best class, then selects the best anchor/class pairs.
    // This preserves distinct high-scoring classes from the same anchor.
    std::vector<float> RankCandidates(const float* src, int rows, int cols, int limit, bool attr,
                                      float threshold, float probability_step) {
        // Concatenating coordinates and scores under one quantization scale
        // can round a sigmoid just above 1. Only tolerate one output bin.
        // Never change the backing tensor or the integer class column.
        const float ceiling = 1.f + probability_step;
        struct Score {
            float value;
            size_t index;
        };
        auto best = [limit](std::vector<Score>& values) {
            auto count = std::min(values.size(), static_cast<size_t>(limit));
            std::partial_sort(values.begin(), values.begin() + count, values.end(),
                              [](const Score& a, const Score& b) {
                                  return a.value > b.value || (a.value == b.value && a.index < b.index);
                              });
            values.resize(count);
        };
        const auto stride = static_cast<size_t>(cols);
        std::vector<Score> anchors;
        anchors.reserve(std::min(rows, limit));
        for (int i = 0; i < rows; ++i) {
            const auto* row = src + static_cast<size_t>(i) * stride;
            // A row below the final score cutoff cannot displace any
            // retained row in either top-k step. Skip its coordinates
            // and attributes before allocating or sorting anything.
            if (row[4] < threshold && (attr || row[5] < threshold))
                continue;
            if (!std::all_of(row, row + 6, [](float f) { return std::isfinite(f); }) || row[4] < 0.f ||
                row[4] > ceiling || (!attr && (row[5] < 0.f || row[5] > ceiling)))
                continue;
            float score = attr ? row[4] : std::max(row[4], row[5]);
            anchors.push_back({std::min(score, 1.f), static_cast<size_t>(i)});
        }
        best(anchors);
        std::vector<float> result;
        result.reserve(anchors.size() * stride);
        if (attr) {
            for (const auto& a : anchors) {
                auto row           = src + a.index * stride;
                const size_t begin = result.size();
                result.insert(result.end(), row, row + stride);
                result[begin + 4] = a.value;
                if (probability_step > 0.f) {
                    for (size_t j = begin + 6; j < result.size(); ++j)
                        if (result[j] > 1.f && result[j] <= ceiling)
                            result[j] = 1.f;
                }
            }
            return result;
        }
        std::vector<Score> pairs;
        pairs.reserve(anchors.size() * 2);
        for (size_t i = 0; i < anchors.size(); ++i) {
            const auto* row = src + anchors[i].index * stride;
            pairs.push_back({std::min(row[4], 1.f), 2 * i});
            pairs.push_back({std::min(row[5], 1.f), 2 * i + 1});
        }
        best(pairs);
        for (const auto& pair : pairs) {
            auto row = src + anchors[pair.index / 2].index * stride;
            result.insert(result.end(), row, row + 4);
            result.push_back(pair.value);
            result.push_back(static_cast<float>(pair.index % 2));
        }
        return result;
    }

    bool ValidFloatTensor(const std::shared_ptr<Blob>& blob) {
        if (!blob || !blob->GetHandle().base || blob->GetBlobDesc().data_type != DATA_TYPE_FLOAT ||
            !UsesHostMemory(blob->GetBlobDesc().device_type))
            return false;
        const auto& dims = blob->GetBlobDesc().dims;
        if (dims.size() != 3)
            return false;
        size_t count = 1;
        for (int dim : dims) {
            if (dim <= 0 || count > static_cast<size_t>(std::numeric_limits<int>::max()) / dim)
                return false;
            count *= dim;
        }
        return true;
    }

}  // namespace

YoloE2EDecodeNode::YoloE2EDecodeNode() : Node() {
    node_type     = NodeType::NODE_YOLO_E2E_DECODE;
    name          = NodeTypeUtils::NodeTypeToStr(NODE_YOLO_E2E_DECODE).append("_0");
    one_blob_only = true;
}

YoloE2EDecodeNode::~YoloE2EDecodeNode() {}

bool YoloE2EDecodeNode::SetDenseProbabilityStep(float step) {
    if (!valid_params_ || !topk_on_host_ || !std::isfinite(step) || step < 0.f || step > 1.f / 32.f)
        return false;
    probability_step_ = step;
    return true;
}

void YoloE2EDecodeNode::LoadParam(Op* op) {
    probability_step_ = 0.f;
    valid_params_     = false;
    auto* post        = dynamic_cast<YoloPost*>(op);
    if (!post)
        return;

    person_attributes_ = post->name == "yolo26_person_attributes_postprocess";
    top_col            = person_attributes_ ? post->person_attribute_columns : 6;
    top_k              = post->top_k;
    base_conf          = post->nms_detection_conf;
    nms_threshold_     = post->nms_threshold;
    raw_output_        = post->raw_output;
    topk_on_host_      = post->topk_on_host;
    if (topk_on_host_ && raw_output_)
        return;
    auto_detect_output_ = !person_attributes_ && post->auto_detect_output;
    input_width_        = post->input_width;
    input_height_       = post->input_height;
    valid_params_       = top_k > 0 && std::isfinite(base_conf) && base_conf >= 0.f && base_conf <= 1.f &&
                    (!person_attributes_ || (!raw_output_ && top_col > kPersonAttributeDetectionColumns)) &&
                    (auto_detect_output_ || !raw_output_ ||
                     (std::isfinite(nms_threshold_) && nms_threshold_ >= 0.f && nms_threshold_ <= 1.f));
}

Status YoloE2EDecodeNode::InferTopShapes() {
    if (!valid_params_ || max_batch <= 0 ||
        static_cast<size_t>(top_k) >
            static_cast<size_t>(std::numeric_limits<int>::max()) / top_col / max_batch)
        return Status(COSMO_NN_ERR_PARAM, "Invalid YOLO E2E decoder parameters");
    top_blob_shapes     = {{max_batch, top_k, top_col}};
    top_blob_data_types = {DataType::DATA_TYPE_FLOAT};
    return Status{COSMO_NN_OK};
}

bool YoloE2EDecodeNode::NeedBottomShapesInfered() {
    return auto_detect_output_;
}

Status YoloE2EDecodeNode::InferTopShapesWithBottoms(std::vector<DimsVector> dims,
                                                    std::vector<DataType> types) {
    RETURN_ON_FAIL(InferTopShapes());
    if (dims.size() != 1 || types.size() != 1 || types[0] != DATA_TYPE_FLOAT)
        return Status(COSMO_NN_ERR_INVALID_INPUT, "YOLO E2E expects one float32 output");
    bool raw_output = false;
    RETURN_ON_FAIL(ValidateLayout(dims[0], raw_output));
    if (dims[0][0] > max_batch)
        return Status(COSMO_NN_ERR_INVALID_INPUT, "YOLO E2E batch exceeds output capacity");
    return Status{COSMO_NN_OK};
}

Status YoloE2EDecodeNode::ValidateLayout(const DimsVector& dims, bool& raw_output) const {
    if (person_attributes_) {
        if (dims.size() != 3 || dims[0] <= 0 || dims[1] <= 0 || dims[2] != top_col)
            return Status(COSMO_NN_ERR_INVALID_INPUT, "Invalid YOLO26 person attribute output layout");
        raw_output = false;
        return Status{COSMO_NN_OK};
    }

    if (topk_on_host_) {
        if (dims.size() != 3 || dims[0] <= 0 || dims[1] <= 0 || dims[2] != 6)
            return Status(COSMO_NN_ERR_INVALID_INPUT,
                          "Expected [B,N,6] pixel xyxy and two class probabilities");
        raw_output = false;
        return Status{COSMO_NN_OK};
    }
    const auto override = auto_detect_output_ ? std::nullopt : std::optional<bool>(raw_output_);
    const auto layout   = ResolveYolo26OutputLayout(dims, override);
    if (layout == Yolo26OutputLayout::kInvalid)
        return Status(COSMO_NN_ERR_INVALID_INPUT, "Invalid YOLO E2E output layout for raw_output mode");
    raw_output = layout == Yolo26OutputLayout::kRaw;
    if (raw_output && (!std::isfinite(nms_threshold_) || nms_threshold_ < 0.f || nms_threshold_ > 1.f))
        return Status(COSMO_NN_ERR_PARAM, "Invalid YOLO raw output NMS threshold");
    return Status{COSMO_NN_OK};
}

size_t YoloE2EDecodeNode::GetBottomCount() {
    return 1;
}
size_t YoloE2EDecodeNode::GetTopCount() {
    return 1;
}

Status YoloE2EDecodeNode::Forward(std::vector<std::shared_ptr<Blob>>& bottom_blobs,
                                  std::vector<std::shared_ptr<Blob>>& top_blobs) {
    if (!valid_params_ || bottom_blobs.size() != 1 || top_blobs.size() != 1 ||
        !ValidFloatTensor(bottom_blobs[0]) || !ValidFloatTensor(top_blobs[0]))
        return Status(COSMO_NN_ERR_INVALID_INPUT, "YOLO E2E expects nonempty 3D float32 tensors");

    auto bottom_blob = bottom_blobs[0];
    auto top_blob    = top_blobs[0];
    RETURN_ON_FAIL(CheckNodeInputOutput(bottom_blob, top_blob, true));
    const auto& bottom_dim = bottom_blob->GetBlobDesc().dims;
    const auto& top_dim    = top_blob->GetBlobDesc().dims;
    const int batch        = bottom_dim[0];
    bool raw_output        = false;
    RETURN_ON_FAIL(ValidateLayout(bottom_dim, raw_output));
    if (batch > max_batch || top_dim[0] < batch || top_dim[1] != top_k || top_dim[2] != top_col)
        return Status(COSMO_NN_ERR_INVALID_INPUT, "YOLO E2E output capacity is insufficient");

    timer.Start();
    const int top_row       = top_dim[1];
    const float* bottom_ptr = static_cast<const float*>(bottom_blob->GetHandle().base);
    float* top_ptr          = static_cast<float*>(top_blob->GetHandle().base);
    // Keep the declared batch capacity across partial-batch calls. The output
    // parser uses the actual source-image count, and unused batches stay zero.
    std::fill(top_ptr, top_ptr + DimsVectorUtils::Count(top_dim), 0.f);

    // Raw BCN outputs contain pixel center xywh and C-4 class probabilities.
    // Ambiguous six-candidate layouts require an explicit raw override.
    if (raw_output) {
        const int channel_count   = bottom_dim.at(1);
        const int candidate_count = bottom_dim.at(2);
        for (int b = 0; b < batch; ++b) {
            const float* src      = bottom_ptr + static_cast<size_t>(b) * channel_count * candidate_count;
            float* dst            = top_ptr + static_cast<size_t>(b) * top_row * top_col;
            const auto detections = DecodeYolo26RawHead(src, static_cast<size_t>(candidate_count),
                                                        static_cast<size_t>(channel_count), base_conf,
                                                        nms_threshold_, static_cast<size_t>(top_k));
            for (size_t i = 0; i < detections.size(); ++i) {
                dst[i * top_col + 0] = detections[i].cx;
                dst[i * top_col + 1] = detections[i].cy;
                dst[i * top_col + 2] = detections[i].width;
                dst[i * top_col + 3] = detections[i].height;
                dst[i * top_col + 4] = detections[i].confidence;
                dst[i * top_col + 5] = static_cast<float>(detections[i].class_id);
            }
        }
        timer.Stop();
        return Status{COSMO_NN_OK};
    }

    const int input_rows = bottom_dim.at(1);
    int box_col          = bottom_dim.at(2);

    for (int b = 0; b < batch; b++) {
        const float* src = bottom_ptr + static_cast<size_t>(b) * input_rows * box_col;
        float* dst       = top_ptr + static_cast<size_t>(b) * top_row * top_col;
        std::vector<float> ranked;
        int box_num = input_rows;
        if (topk_on_host_) {
            ranked  = RankCandidates(src, input_rows, box_col, top_k, person_attributes_, base_conf,
                                     probability_step_);
            box_num = static_cast<int>(ranked.size() / static_cast<size_t>(box_col));
            src     = ranked.data();
        }

        // Auto-detect normalized coordinates from raw (x1,y1,x2,y2)
        bool is_normalized = false;
        if (!topk_on_host_ && !person_attributes_ && input_width_ > 0 && input_height_ > 0) {
            is_normalized   = true;
            int check_count = std::min(20, box_num);
            for (int i = 0; i < check_count && is_normalized; i++) {
                float x1 = src[i * box_col + 0];
                float y1 = src[i * box_col + 1];
                float x2 = src[i * box_col + 2];
                float y2 = src[i * box_col + 3];
                float sc = src[i * box_col + 4];
                if (std::isnan(sc) || sc < base_conf)
                    continue;
                if (x1 > 1.0f || y1 > 1.0f || x2 > 1.0f || y2 > 1.0f) {
                    is_normalized = false;
                }
            }
        }

        if (is_normalized) {
            LOG_DEBUG(
                "[YoloE2EDecodeNode] batch {}: detected normalized coordinates, denormalizing by [{}x{}]", b,
                input_width_, input_height_);
        }

        int valid_count = 0;
        if (person_attributes_ && std::isfinite(nms_threshold_) && nms_threshold_ > 0.f &&
            nms_threshold_ < 1.f) {
            std::vector<int> candidates;
            candidates.reserve(static_cast<size_t>(box_num));
            for (int i = 0; i < box_num; i++) {
                float x1       = src[i * box_col + 0];
                float y1       = src[i * box_col + 1];
                float x2       = src[i * box_col + 2];
                float y2       = src[i * box_col + 3];
                float score    = src[i * box_col + 4];
                float class_id = src[i * box_col + 5];
                bool valid     = std::isfinite(x1) && std::isfinite(y1) && std::isfinite(x2) &&
                             std::isfinite(y2) && x2 > x1 && y2 > y1 && std::isfinite(score) && score > 0.f &&
                             score <= 1.f && score >= base_conf && class_id == 0.f;
                for (int k = kPersonAttributeDetectionColumns; k < box_col && valid; ++k) {
                    const float attribute = src[i * box_col + k];
                    valid                 = std::isfinite(attribute) && attribute >= 0.f && attribute <= 1.f;
                }
                if (valid) {
                    candidates.push_back(i);
                }
            }
            std::stable_sort(candidates.begin(), candidates.end(), [src, box_col](int a, int b) {
                return src[a * box_col + 4] > src[b * box_col + 4];
            });
            std::vector<int> kept;
            kept.reserve(candidates.size());
            for (int idx : candidates) {
                if (valid_count >= top_k)
                    break;
                const float ax1  = src[idx * box_col + 0];
                const float ay1  = src[idx * box_col + 1];
                const float ax2  = src[idx * box_col + 2];
                const float ay2  = src[idx * box_col + 3];
                const float area = (ax2 - ax1) * (ay2 - ay1);
                bool suppressed  = false;
                for (int kidx : kept) {
                    const float bx1   = src[kidx * box_col + 0];
                    const float by1   = src[kidx * box_col + 1];
                    const float bx2   = src[kidx * box_col + 2];
                    const float by2   = src[kidx * box_col + 3];
                    const float ix1   = std::max(ax1, bx1);
                    const float iy1   = std::max(ay1, by1);
                    const float ix2   = std::min(ax2, bx2);
                    const float iy2   = std::min(ay2, by2);
                    const float iw    = std::max(0.f, ix2 - ix1);
                    const float ih    = std::max(0.f, iy2 - iy1);
                    const float inter = iw * ih;
                    if (inter <= 0.f)
                        continue;
                    const float barea = (bx2 - bx1) * (by2 - by1);
                    const float denom = area + barea - inter;
                    if (denom > 0.f && (inter / denom) > nms_threshold_) {
                        suppressed = true;
                        break;
                    }
                }
                if (suppressed)
                    continue;
                kept.push_back(idx);
                const float cx = (ax1 + ax2) * 0.5f;
                const float cy = (ay1 + ay2) * 0.5f;
                const float w  = ax2 - ax1;
                const float h  = ay2 - ay1;
                if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(w) || !std::isfinite(h))
                    continue;
                dst[valid_count * top_col + 0] = cx;
                dst[valid_count * top_col + 1] = cy;
                dst[valid_count * top_col + 2] = w;
                dst[valid_count * top_col + 3] = h;
                dst[valid_count * top_col + 4] = src[idx * box_col + 4];
                dst[valid_count * top_col + 5] = src[idx * box_col + 5];
                const auto* source_scores      = src + idx * box_col + kPersonAttributeDetectionColumns;
                auto* target_scores = dst + valid_count * top_col + kPersonAttributeDetectionColumns;
                std::copy_n(source_scores, box_col - kPersonAttributeDetectionColumns, target_scores);
                valid_count++;
            }
            continue;
        }

        for (int i = 0; i < box_num && valid_count < top_k; i++) {
            float x1       = src[i * box_col + 0];
            float y1       = src[i * box_col + 1];
            float x2       = src[i * box_col + 2];
            float y2       = src[i * box_col + 3];
            float score    = src[i * box_col + 4];
            float class_id = src[i * box_col + 5];

            if (person_attributes_) {
                bool valid = std::isfinite(x1) && std::isfinite(y1) && std::isfinite(x2) &&
                             std::isfinite(y2) && x2 > x1 && y2 > y1 && std::isfinite(score) && score > 0.f &&
                             score <= 1.f && score >= base_conf && class_id == 0.f;
                for (int k = kPersonAttributeDetectionColumns; k < box_col && valid; ++k) {
                    const float attribute = src[i * box_col + k];
                    valid                 = std::isfinite(attribute) && attribute >= 0.f && attribute <= 1.f;
                }
                if (!valid)
                    continue;
            } else if (std::isnan(score) || score < base_conf) {
                continue;
            }

            // Denormalize if model outputs normalized coordinates
            if (is_normalized) {
                x1 *= input_width_;
                y1 *= input_height_;
                x2 *= input_width_;
                y2 *= input_height_;
            }

            // xyxy → xywh center format for framework compatibility
            float cx = (x1 + x2) * 0.5f;
            float cy = (y1 + y2) * 0.5f;
            float w  = x2 - x1;
            float h  = y2 - y1;

            if (person_attributes_ &&
                (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(w) || !std::isfinite(h)))
                continue;

            dst[valid_count * top_col + 0] = cx;
            dst[valid_count * top_col + 1] = cy;
            dst[valid_count * top_col + 2] = w;
            dst[valid_count * top_col + 3] = h;
            dst[valid_count * top_col + 4] = score;
            dst[valid_count * top_col + 5] = class_id;
            if (person_attributes_) {
                const auto* source_scores = src + i * box_col + kPersonAttributeDetectionColumns;
                auto* target_scores       = dst + valid_count * top_col + kPersonAttributeDetectionColumns;
                std::copy_n(source_scores, box_col - kPersonAttributeDetectionColumns, target_scores);
            }
            valid_count++;
        }
    }

    timer.Stop();
    return Status{COSMO_NN_OK};
}

}  // namespace cosmo::nn
