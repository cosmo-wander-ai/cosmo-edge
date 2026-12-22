#include <array>
#include <memory>
#include <vector>

#include "catch_amalgamated.hpp"
#include "nn/node/yolo_decode_node.h"
#include "nn/pipeline/pipeline_utils.h"
#include "nn/utils/op.h"

namespace cosmo::nn {
namespace {

    struct YoloDecodeTensor {
        std::vector<float> values;
        std::shared_ptr<Blob> blob;

        YoloDecodeTensor(DimsVector dims, std::vector<float> data) : values(std::move(data)) {
            BlobDesc desc;
            desc.device_type = DEVICE_NAIVE;
            desc.data_type   = DATA_TYPE_FLOAT;
            desc.dims        = std::move(dims);
            BlobHandle handle;
            handle.base = values.empty() ? nullptr : values.data();
            blob        = std::make_shared<Blob>(desc, handle);
        }
    };

    struct YoloDecoderFixture {
        YoloDecodeNode node;
        YoloDecodeTensor output;

        explicit YoloDecoderFixture(int top_k = 2, float nms = 0.5f, float conf = 0.25f, int width = 640,
                                    int height = 480)
            : output({1, top_k, 6}, std::vector<float>(top_k * 6, -1.0f)) {
            auto op = pipeline_utils::MakeYoloPostOp(nms, conf, top_k, width, height);
            node.SetMaxBatch(1);
            node.LoadParam(op.get());
            REQUIRE((node.InferTopShapes() == COSMO_NN_OK));
        }

        Status Forward(YoloDecodeTensor& input) {
            std::vector<std::shared_ptr<Blob>> bottoms{input.blob};
            std::vector<std::shared_ptr<Blob>> tops{output.blob};
            return node.Forward(bottoms, tops);
        }

        void CheckRow(int row, const std::array<float, 6>& expected) const {
            const int offset = row * 6;
            for (int c = 0; c < 6; ++c)
                CHECK(output.values[offset + c] == Catch::Approx(expected[c]));
        }
    };

    TEST_CASE("YoloDecodeNode compacts surviving detections past suppressed top_k candidates",
              "[nn][yolo][decode]") {
        // Three overlapping boxes for class 0 (two suppressed by NMS) and one distinct box for class 1.
        // With top_k = 2, the surviving class 1 detection sits at index 3 of the sorted pre-NMS list
        // and must be compacted into row 1 without leaving a zero hole or being truncated.
        YoloDecodeTensor input{{1, 4, 7},
                               {
                                   100.0f, 100.0f, 40.0f, 40.0f, 1.0f, 0.90f, 0.05f,  // kept (class 0)
                                   101.0f, 100.0f, 40.0f, 40.0f, 1.0f, 0.85f, 0.05f,  // suppressed
                                   100.0f, 101.0f, 40.0f, 40.0f, 1.0f, 0.80f, 0.05f,  // suppressed
                                   300.0f, 200.0f, 50.0f, 60.0f, 1.0f, 0.05f, 0.70f,  // kept (class 1)
                               }};
        YoloDecoderFixture decoder(/*top_k=*/2, /*nms=*/0.5f, /*conf=*/0.25f);

        REQUIRE((decoder.Forward(input) == COSMO_NN_OK));
        decoder.CheckRow(0, {100.0f, 100.0f, 40.0f, 40.0f, 0.90f, 0.0f});
        decoder.CheckRow(1, {300.0f, 200.0f, 50.0f, 60.0f, 0.70f, 1.0f});
    }

    TEST_CASE("YoloDecodeNode denormalizes unit-range coordinates on surviving detections",
              "[nn][yolo][decode]") {
        YoloDecodeTensor input{{1, 2, 7},
                               {
                                   0.5f, 0.5f, 0.25f, 0.5f, 1.0f, 0.90f, 0.10f,  // kept
                                   0.5f, 0.5f, 0.25f, 0.5f, 1.0f, 0.80f, 0.10f,  // suppressed duplicate
                               }};
        YoloDecoderFixture decoder(/*top_k=*/2, /*nms=*/0.5f, /*conf=*/0.25f, /*width=*/200, /*height=*/100);

        REQUIRE((decoder.Forward(input) == COSMO_NN_OK));
        decoder.CheckRow(0, {100.0f, 50.0f, 50.0f, 50.0f, 0.90f, 0.0f});
        decoder.CheckRow(1, {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f});
    }

    TEST_CASE("YoloDecodeNode handles zero-area boxes without NaN in IoU", "[nn][yolo][decode]") {
        YoloDecodeTensor input{{1, 2, 6}, {50, 50, 0, 0, 1, 0.9f, 50, 50, 0, 0, 1, 0.8f}};
        YoloDecoderFixture decoder(/*top_k=*/2, /*nms=*/0.5f, /*conf=*/0.25f);

        REQUIRE((decoder.Forward(input) == COSMO_NN_OK));
        decoder.CheckRow(0, {50.0f, 50.0f, 0.0f, 0.0f, 0.90f, 0.0f});
        decoder.CheckRow(1, {50.0f, 50.0f, 0.0f, 0.0f, 0.80f, 0.0f});
    }

    TEST_CASE("YoloDecodeNode rejects invalid shapes, null blobs, and mismatched op params",
              "[nn][yolo][decode]") {
        YoloDecodeNode node;
        UnknownOp wrong_op;
        node.LoadParam(&wrong_op);  // Must not dereference null dynamic_cast result.

        YoloDecoderFixture decoder(/*top_k=*/2);

        SECTION("bottom tensor with no class columns is rejected") {
            YoloDecodeTensor bad_cols{{1, 1, 5}, {10.0f, 20.0f, 30.0f, 40.0f, 0.9f}};
            CHECK_FALSE(bool(decoder.Forward(bad_cols)));
        }

        SECTION("non-3D bottom tensor is rejected") {
            YoloDecodeTensor bad_rank{{1, 6}, {10.0f, 20.0f, 30.0f, 40.0f, 0.9f, 0.9f}};
            CHECK_FALSE(bool(decoder.Forward(bad_rank)));
        }

        SECTION("null top blob fails cleanly before ResetTopBlob") {
            YoloDecodeTensor valid_input{{1, 1, 6}, {10.0f, 20.0f, 30.0f, 40.0f, 0.9f, 0.9f}};
            std::vector<std::shared_ptr<Blob>> bottoms{valid_input.blob};
            std::vector<std::shared_ptr<Blob>> tops{nullptr};
            CHECK_FALSE(bool(decoder.node.Forward(bottoms, tops)));
        }
    }

}  // namespace
}  // namespace cosmo::nn
