#include "nn/utils/net_utils.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>
#include <sstream>
#include <utility>
#include <vector>

#include "Eigen/Dense"

#ifdef COSMO_AXERA_FACE_ISOLATED_DEVICE_TEST
#include "nn/device/axera/axera_face_diagnostics.h"
#endif
#ifdef COSMO_NN_USE_HOST_BACKEND
#include "nn/device/cpu/cpu_dino_encode_node.h"
#else
#include "nn/device/sophon/sophon_dino_encode_node.h"
#endif
#include "nn/utils/dims_vector_utils.h"
#include "nn/utils/person_attribute_layout.h"
#include "nn/utils/resize_geometry.h"
#include "tokenizers_c.h"

#ifdef COSMO_NN_USE_SOPHON_BACKEND
#include "bmcv_api.h"
#include "bmcv_api_ext.h"
#include "bmlib_runtime.h"
#include "bmruntime_cpp.h"
#endif

namespace cosmo::nn {

Size::Size(int w) : Size(w, 0) {}

Size::Size(int w, int h) : width(w), height(h) {}

static ObjectInfo ScaleSize(const ObjectInfo& info, Size old_, Size new_) {
    float scale_x = new_.width / float(old_.width);
    float scale_y = new_.height / float(old_.height);

    ObjectInfo new_info;
    new_info.class_id   = info.class_id;
    new_info.confidence = info.confidence;
    new_info.angle      = info.angle;
    new_info.class_name = info.class_name;

    int x_min = std::min(info.x1, info.x2) * scale_x;
    int x_max = std::max(info.x1, info.x2) * scale_x;
    int y_min = std::min(info.y1, info.y2) * scale_y;
    int y_max = std::max(info.y1, info.y2) * scale_y;

    x_min = std::min(std::max(x_min, 0), new_.width - 1);
    x_max = std::min(std::max(x_max, 0), new_.width - 1);
    y_min = std::min(std::max(y_min, 0), new_.height - 1);
    y_max = std::min(std::max(y_max, 0), new_.height - 1);

    new_info.x1 = x_min;
    new_info.x2 = x_max;
    new_info.y1 = y_min;
    new_info.y2 = y_max;

    // key point
    std::vector<std::pair<float, float>> key_points;
    std::transform(
        info.key_points.begin(), info.key_points.end(), std::back_inserter(key_points),
        [=](const auto& item) { return std::make_pair(item.first * scale_x, item.second * scale_y); });
    new_info.key_points = key_points;

    // key point 3d
    std::vector<triple<float, float, float>> key_points_3d;
    std::transform(info.key_points_3d.begin(), info.key_points_3d.end(), std::back_inserter(key_points_3d),
                   [=](const auto& item) {
                       return triple<float, float, float>{std::get<0>(item) * scale_x,
                                                          std::get<1>(item) * scale_y, std::get<2>(item)};
                   });
    new_info.key_points_3d = key_points_3d;

    new_info.key_point_confidences = info.key_point_confidences;

    return new_info;
}

static ObjectInfo AddOffset(const ObjectInfo& info, float offset_x, float offset_y) {
    ObjectInfo offset_info;
    offset_info.angle      = info.angle;
    offset_info.class_id   = info.class_id;
    offset_info.confidence = info.confidence;
    offset_info.class_name = info.class_name;

    offset_info.x1 = info.x1 + offset_x;
    offset_info.x2 = info.x2 + offset_x;
    offset_info.y1 = info.y1 + offset_y;
    offset_info.y2 = info.y2 + offset_y;

    // key point
    std::vector<std::pair<float, float>> key_points;
    std::transform(
        info.key_points.begin(), info.key_points.end(), std::back_inserter(key_points),
        [=](const auto& item) { return std::make_pair(item.first + offset_x, item.second + offset_y); });
    offset_info.key_points = key_points;

    // key point 3d
    std::vector<triple<float, float, float>> key_points_3d;
    std::transform(info.key_points_3d.begin(), info.key_points_3d.end(), std::back_inserter(key_points_3d),
                   [=](const auto& item) {
                       return triple<float, float, float>{std::get<0>(item) + offset_x,
                                                          std::get<1>(item) + offset_y, std::get<2>(item)};
                   });
    offset_info.key_points_3d = key_points_3d;

    offset_info.key_point_confidences = info.key_point_confidences;

    return offset_info;
}

float NetUtils::Clamp(float x, float low, float high) {
    return std::max(low, std::min(x, high));
}

float NetUtils::Exp(float x, int terms) {
    float result = 1.0;
    float term   = 1.0;

    for (int i = 1; i <= terms; ++i) {
        term *= x / i;
        result += term;
    }

    return result;
}

float NetUtils::Sigmoid(float x) {
    return 1.0 / (1.0 + Exp(-x, 10));
}

void NetUtils::SwapYUV_I420toYUV_NV12(const unsigned char* i420bytes, unsigned char* nv12bytes, int width,
                                      int height) {
    int nLenY = width * height;
    int nLenU = nLenY / 4;

    memcpy(nv12bytes, i420bytes, width * height);

    for (int i = 0; i < nLenU; i++) {
        nv12bytes[nLenY + 2 * i]     = i420bytes[nLenY + i];          // U
        nv12bytes[nLenY + 2 * i + 1] = i420bytes[nLenY + nLenU + i];  // V
    }
}

void NetUtils::NMS(std::vector<ObjectInfo>& input, std::vector<ObjectInfo>& output, float iou_threshold_) {
#ifdef COSMO_AXERA_FACE_ISOLATED_DEVICE_TEST
    cosmo::nn::axera::diagnostics::RecordCpuNms();
#endif
    std::sort(input.begin(), input.end(),
              [](const ObjectInfo& a, const ObjectInfo& b) { return a.confidence > b.confidence; });
    output.clear();

    int bbox_num = input.size();
    std::vector<int> merged(bbox_num, 0);
    for (int i = 0; i < bbox_num; i++) {
        if (merged.at(i))
            continue;

        std::vector<ObjectInfo> buf;
        buf.push_back(input.at(i));

        merged.at(i) = 1;

        float h0    = input.at(i).y2 - input.at(i).y1;
        float w0    = input.at(i).x2 - input.at(i).x1;
        float area0 = h0 * w0;

        for (int j = i + 1; j < bbox_num; j++) {
            if (merged.at(j))
                continue;

            float inner_x1 = input.at(i).x1 > input.at(j).x1 ? input.at(i).x1 : input.at(j).x1;
            float inner_y1 = input.at(i).y1 > input.at(j).y1 ? input.at(i).y1 : input.at(j).y1;

            float inner_x2 = input.at(i).x2 < input.at(j).x2 ? input.at(i).x2 : input.at(j).x2;
            float inner_y2 = input.at(i).y2 < input.at(j).y2 ? input.at(i).y2 : input.at(j).y2;

            float inner_h = inner_y2 - inner_y1;
            float inner_w = inner_x2 - inner_x1;

            if (inner_h <= 0 || inner_w <= 0)
                continue;

            float inner_area = inner_h * inner_w;

            float h1 = input.at(j).y2 - input.at(j).y1;
            float w1 = input.at(j).x2 - input.at(j).x1;

            float area1 = h1 * w1;

            float score = inner_area / (area0 + area1 - inner_area);
            if (score > iou_threshold_) {
                merged.at(j) = 1;
                buf.push_back(input.at(j));
            }
        }

        output.push_back(buf.at(0));
    }
}

static Rect DetectorResizeRegion(Size source, const Resize& resize) {
    if (resize.dsize.size() < 2)
        return {};
    return CalculateResizeRegion(source.width, source.height, resize.dsize[1], resize.dsize[0],
                                 resize.gravity);
}

static ObjectInfoV1 UndoDetectorResize(ObjectInfoV1 obj, Size source, const Rect& region) {
    const float scale_x = static_cast<float>(source.width) / region.width;
    const float scale_y = static_cast<float>(source.height) / region.height;
    const auto map_x    = [&](float value) {
        return std::clamp((value - region.x) * scale_x, 0.f, static_cast<float>(source.width - 1));
    };
    const auto map_y = [&](float value) {
        return std::clamp((value - region.y) * scale_y, 0.f, static_cast<float>(source.height - 1));
    };
    obj.x1 = map_x(obj.x1);
    obj.x2 = map_x(obj.x2);
    obj.y1 = map_y(obj.y1);
    obj.y2 = map_y(obj.y2);
    return obj;
}

static Status PickDetectionObjectsWithResize(std::shared_ptr<Blob>& blob,
                                             const std::vector<Size>& input_sizes, Size net_input_size,
                                             const std::vector<int>& selected_indcies,
                                             const std::vector<float>& selected_thresholds,
                                             const std::vector<std::string>& selected_label,
                                             std::vector<std::vector<ObjectInfoV1>>& detects,
                                             const Resize* resize) {
    auto desc   = blob->GetBlobDesc();
    auto dims   = desc.dims;
    auto handle = blob->GetHandle();

    float* data = static_cast<float*>(handle.base);

    int batch_size = dims.at(0);
    int row        = dims.at(1);
    int col        = dims.at(2);

    // Support partial batch: only process the number of images actually provided
    int actual_batch = static_cast<int>(input_sizes.size());
    if (actual_batch > batch_size)
        return Status(COSMO_NN_ERR_PARAM, "Incompatible batch size: input images more than model batch");

    // Fallback when no labels configured: accept all classes with default threshold 0.25
    const float default_threshold = 0.25f;
    bool use_fallback             = selected_indcies.empty();

    for (int b = 0; b < actual_batch; b++) {
        const auto image  = input_sizes.at(b);
        const auto region = resize ? DetectorResizeRegion(image, *resize) : Rect{};
        if (resize && region.empty())
            return Status(COSMO_NN_ERR_INVALID_INPUT, "Invalid detection resize region");
        float* b_data = data + b * row * col;
        std::vector<ObjectInfoV1> extracted_objs;
        for (int i = 0; i < row; i++) {
            // center
            float x      = b_data[i * col + 0];
            float y      = b_data[i * col + 1];
            float w      = b_data[i * col + 2];
            float h      = b_data[i * col + 3];
            float c      = b_data[i * col + 4];
            int class_id = static_cast<int>(b_data[i * col + 5]);

            if (std::isnan(c))
                continue;

            int index = -1;
            if (use_fallback) {
                index = 0;  // use default for all
            } else {
                auto iter = std::find(selected_indcies.begin(), selected_indcies.end(), class_id);
                if (iter == selected_indcies.end())
                    continue;
                index = static_cast<int>(iter - selected_indcies.begin());
            }

            float thresh = (use_fallback || index >= static_cast<int>(selected_thresholds.size()))
                               ? default_threshold
                               : selected_thresholds.at(index);
            if (c < thresh)
                continue;

            // compute bbox coords
            float x1 = x - w / 2;
            float y1 = y - h / 2;
            float x2 = x + w / 2;
            float y2 = y + h / 2;
            if (resize &&
                (!std::isfinite(x1) || !std::isfinite(y1) || !std::isfinite(x2) || !std::isfinite(y2)))
                continue;

            ObjectInfoV1 obj_info;
            obj_info.x1 = x1;
            obj_info.y1 = y1;
            obj_info.x2 = x2;
            obj_info.y2 = y2;

            ClassifyInfo info;
            info.confidence = c;
            info.class_id   = class_id;
            if (use_fallback || index >= static_cast<int>(selected_label.size())) {
                char buf[32];
                snprintf(buf, sizeof(buf), "class_%d", class_id);
                info.class_name = buf;
            } else {
                info.class_name = selected_label.at(index);
            }

            obj_info.infos.push_back(info);

            extracted_objs.emplace_back(obj_info);
        }

        std::transform(extracted_objs.begin(), extracted_objs.end(), extracted_objs.begin(),
                       [&](const ObjectInfoV1& obj) {
                           return resize ? UndoDetectorResize(obj, image, region)
                                         : NetUtils::AdjustSize(obj, net_input_size, image, 2);
                       });

        detects.push_back(extracted_objs);
    }

    return Status{COSMO_NN_OK};
}

Status NetUtils::PickDetectionObjects(std::shared_ptr<Blob>& blob, const std::vector<Size>& input_sizes,
                                      Size net_input_size, std::vector<int> selected_indcies,
                                      const std::vector<float>& selected_thresholds,
                                      const std::vector<std::string>& selected_label,
                                      std::vector<std::vector<ObjectInfoV1>>& detects) {
    return PickDetectionObjectsWithResize(blob, input_sizes, net_input_size, selected_indcies,
                                          selected_thresholds, selected_label, detects, nullptr);
}

ObjectInfo NetUtils::AdjustSize(const ObjectInfo& info, Size old_, Size new_, int gravity) {
    float old_aspect = old_.height / (float)(old_.width + FLT_EPSILON);
    float new_aspect = new_.height / (float)(new_.width + FLT_EPSILON);

    if (gravity == 2) {
        if (new_aspect > old_aspect) {
            float old_aspect_width = new_.height / old_aspect;
            auto info_aspect       = ScaleSize(info, old_, Size(old_aspect_width, new_.height));

            float offset_x = (old_aspect_width - new_.width) / 2;
            return AddOffset(info_aspect, -offset_x, 0);
        } else {
            float old_aspect_height = new_.width * old_aspect;
            auto info_aspect        = ScaleSize(info, old_, Size(new_.width, old_aspect_height));

            float offset_y = (old_aspect_height - new_.height) / 2;
            return AddOffset(info_aspect, 0, -offset_y);
        }
    } else if (gravity == 1) {
        if (new_aspect > old_aspect) {
            float old_aspect_height = new_.width * old_aspect;
            auto info_aspect        = ScaleSize(info, old_, Size(new_.width, old_aspect_height));

            float offset_y = (old_aspect_height - new_.height) / 2;
            return AddOffset(info_aspect, 0, -offset_y);
        } else {
            float old_aspect_width = new_.height / old_aspect;
            auto info_aspect       = ScaleSize(info, old_, Size(old_aspect_width, new_.height));

            float offset_x = (old_aspect_width - new_.width) / 2;
            return AddOffset(info_aspect, -offset_x, 0);
        }
    } else {
        return ScaleSize(info, old_, new_);
    }
}

ObjectInfoV1 NetUtils::AdjustSize(const ObjectInfoV1& info_v1, Size old_, Size new_, int gravity) {
    ObjectInfo info;
    info.x1 = info_v1.x1;
    info.x2 = info_v1.x2;
    info.y1 = info_v1.y1;
    info.y2 = info_v1.y2;

    auto adjusted_info =
        AdjustSize(info, Size(old_.width, old_.height), Size(new_.width, new_.height), gravity);

    ObjectInfoV1 result = info_v1;
    result.x1           = adjusted_info.x1;
    result.x2           = adjusted_info.x2;
    result.y1           = adjusted_info.y1;
    result.y2           = adjusted_info.y2;

    return result;
}

Status NetUtils::GenerateCropResizeParam(CropResize* crop_resize, int left, int top, int right, int bottom,
                                         Size size, CropResizeParam& param) {
    if (!crop_resize)
        return Status(COSMO_NN_ERR_NULL_PARAM, "Op crop_resize must not be nullptr");

    int x1 = left;
    int y1 = top;
    int x2 = right;
    int y2 = bottom;
    int w  = x2 - x1 + 1;
    int h  = y2 - y1 + 1;

    if (crop_resize->square) {
        int base_len = 0;
        if (crop_resize->square_mode == 0) {
            base_len = std::max(w, h);
        } else if (crop_resize->square_mode == 1) {
            base_len = std::min(w, h);
        } else if (crop_resize->square_mode == 2) {
            base_len = (w + h) / 2;
        } else {
            return Status(COSMO_NN_ERR_PARAM, "Invalid square mode");
        }

        int center_x = left + w / 2;
        int center_y = top + h / 2;

        x1 = center_x - base_len * (crop_resize->w_left_crop.at(0) + 0.5f);
        x2 = center_x + base_len * (crop_resize->w_right_crop.at(0) + 0.5f);
        y1 = center_y - base_len * (crop_resize->h_top_crop.at(0) + 0.5f);
        y2 = center_y + base_len * (crop_resize->h_bottom_crop.at(0) + 0.5f);

        x1 = std::max(0, x1);
        y1 = std::max(0, y1);
        x2 = std::min(x2, size.width - 1);
        y2 = std::min(y2, size.height - 1);

        param.top_left_x = x1;
        param.top_left_y = y1;
        param.width      = x2 - x1 + 1;
        param.height     = y2 - y1 + 1;
        param.gravity    = crop_resize->gravity;
        param.dst_height = crop_resize->dsize[0];
        param.dst_width  = crop_resize->dsize[1];
        param.val        = crop_resize->color.at(0);
        return Status{COSMO_NN_OK};
    }

    // Unified signed ratio: negative or 0 means crop, positive means expand
    float top_ratio    = crop_resize->h_top_crop.at(0);
    float bottom_ratio = crop_resize->h_bottom_crop.at(0);
    float left_ratio   = crop_resize->w_left_crop.at(0);
    float right_ratio  = crop_resize->w_right_crop.at(0);

    x1 -= w * left_ratio;
    y1 -= h * top_ratio;
    x2 += w * right_ratio;
    y2 += h * bottom_ratio;

    x1 = std::max(0, x1);
    y1 = std::max(0, y1);
    x2 = std::min(x2, size.width - 1);
    y2 = std::min(y2, size.height - 1);

    param.top_left_x = x1;
    param.top_left_y = y1;
    param.width      = x2 - x1 + 1;
    param.height     = y2 - y1 + 1;
    param.gravity    = crop_resize->gravity;
    param.dst_height = crop_resize->dsize[0];
    param.dst_width  = crop_resize->dsize[1];
    param.val        = crop_resize->color.at(0);
    return Status{COSMO_NN_OK};
}

Status NetUtils::ParseDetectionOutput(const std::vector<std::shared_ptr<Blob>>& blobs,
                                      const std::vector<Size>& image_sizes, Size net_input_size,
                                      const std::vector<int>& selected_indcies,
                                      const std::vector<float>& selected_thresholds,
                                      const std::vector<std::string>& selected_label,
                                      std::vector<std::vector<ObjectInfoV1>>& detects) {
    return ParseDetectionOutput(blobs, image_sizes, net_input_size, selected_indcies, selected_thresholds,
                                selected_label, detects, nullptr);
}

Status NetUtils::ParseDetectionOutput(const std::vector<std::shared_ptr<Blob>>& blobs,
                                      const std::vector<Size>& image_sizes, Size net_input_size,
                                      const std::vector<int>& selected_indcies,
                                      const std::vector<float>& selected_thresholds,
                                      const std::vector<std::string>& selected_label,
                                      std::vector<std::vector<ObjectInfoV1>>& detects, const Resize* resize) {
    auto blob_count = blobs.size();
    if (blob_count != 1)
        return Status(COSMO_NN_ERR_INVALID_INPUT, "Only support single output");

    auto output_blob = blobs.at(0);

    return PickDetectionObjectsWithResize(output_blob, image_sizes, net_input_size, selected_indcies,
                                          selected_thresholds, selected_label, detects, resize);
}

Status NetUtils::ParsePersonAttributesOutput(const std::vector<std::shared_ptr<Blob>>& blobs,
                                             const std::vector<Size>& image_sizes, Size net_input_size,
                                             float person_threshold, const std::string& person_label,
                                             std::vector<std::vector<ObjectInfoV1>>& detects,
                                             const std::vector<std::string>& attribute_names) {
    return ParsePersonAttributesOutput(blobs, image_sizes, net_input_size, person_threshold, person_label,
                                       detects, attribute_names, nullptr);
}

Status NetUtils::ParsePersonAttributesOutput(const std::vector<std::shared_ptr<Blob>>& blobs,
                                             const std::vector<Size>& image_sizes, Size net_input_size,
                                             float person_threshold, const std::string& person_label,
                                             std::vector<std::vector<ObjectInfoV1>>& detects,
                                             const std::vector<std::string>& attribute_names,
                                             const Resize* resize) {
    detects.clear();
    if (blobs.size() != 1 || !blobs[0] || !blobs[0]->GetHandle().base ||
        blobs[0]->GetBlobDesc().data_type != DATA_TYPE_FLOAT ||
        !UsesHostMemory(blobs[0]->GetBlobDesc().device_type) || net_input_size.width <= 0 ||
        net_input_size.height <= 0 || !std::isfinite(person_threshold) || person_threshold < 0.f ||
        person_threshold > 1.f || person_label.empty())
        return Status(COSMO_NN_ERR_INVALID_INPUT, "Invalid person-attribute parser input");
    const auto& dims        = blobs[0]->GetBlobDesc().dims;
    const int row_width     = dims.size() == 3 ? dims[2] : 0;
    const auto legacy_names = attribute_names.empty() ? ResolvePersonAttributeNames(row_width) : std::nullopt;
    const auto& names       = legacy_names ? *legacy_names : attribute_names;
    if (row_width <= kPersonAttributeDetectionColumns ||
        names.size() != static_cast<size_t>(row_width - kPersonAttributeDetectionColumns) || dims[0] <= 0 ||
        dims[1] <= 0 || image_sizes.size() > static_cast<size_t>(dims[0]) ||
        static_cast<size_t>(dims[0]) >
            std::numeric_limits<int>::max() / static_cast<size_t>(row_width) / dims[1])
        return Status(COSMO_NN_ERR_INVALID_INPUT,
                      "Expected [B,N,6+K] output matching person attribute names");
    if (std::any_of(image_sizes.begin(), image_sizes.end(),
                    [](const Size& size) { return size.width <= 0 || size.height <= 0; }))
        return Status(COSMO_NN_ERR_INVALID_INPUT, "Invalid original image size");
    const float* data = static_cast<const float*>(blobs[0]->GetHandle().base);
    for (size_t batch = 0; batch < image_sizes.size(); ++batch) {
        const Size image  = image_sizes[batch];
        const auto region = resize ? DetectorResizeRegion(image, *resize) : Rect{};
        if (resize && region.empty())
            return Status(COSMO_NN_ERR_INVALID_INPUT, "Invalid person attribute resize region");
        // Match AdjustSize's intermediate size while checking its float-to-int
        // conversions before they happen. No coordinates are clipped here.
        const float old_aspect =
            net_input_size.height / (static_cast<float>(net_input_size.width) + FLT_EPSILON);
        const float new_aspect    = image.height / (static_cast<float>(image.width) + FLT_EPSILON);
        const float mapped_width  = new_aspect > old_aspect ? image.height / old_aspect : image.width;
        const float mapped_height = new_aspect > old_aspect ? image.height : image.width * old_aspect;
        const double int_bound    = static_cast<double>(std::numeric_limits<int>::max()) - 256.;
        if (!std::isfinite(mapped_width) || !std::isfinite(mapped_height) || mapped_width < 1.f ||
            mapped_height < 1.f || mapped_width >= int_bound || mapped_height >= int_bound)
            return Status(COSMO_NN_ERR_INVALID_INPUT, "Unrepresentable mapped image size");
        const float scale_x = static_cast<int>(mapped_width) / static_cast<float>(net_input_size.width);
        const float scale_y = static_cast<int>(mapped_height) / static_cast<float>(net_input_size.height);
        std::vector<ObjectInfoV1> objects;
        const float* rows = data + batch * static_cast<size_t>(dims[1]) * row_width;
        for (int row = 0; row < dims[1]; ++row) {
            const float* p = rows + static_cast<size_t>(row) * row_width;
            bool valid     = std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) &&
                         std::isfinite(p[3]) && p[2] > 0.f && p[3] > 0.f && std::isfinite(p[4]) &&
                         p[4] > 0.f && p[4] <= 1.f && p[4] >= person_threshold && p[5] == 0.f;
            for (int k = kPersonAttributeDetectionColumns; k < row_width && valid; ++k)
                valid = std::isfinite(p[k]) && p[k] >= 0.f && p[k] <= 1.f;
            if (!valid)
                continue;
            ObjectInfoV1 obj;
            obj.x1 = p[0] - p[2] * 0.5f;
            obj.y1 = p[1] - p[3] * 0.5f;
            obj.x2 = p[0] + p[2] * 0.5f;
            obj.y2 = p[1] + p[3] * 0.5f;
            // AdjustSize converts scaled coordinates to int before clipping.
            // Reject unrepresentable values before that conversion, preserving
            // the existing mapping for all finite, representable boxes.
            if (!std::isfinite(obj.x1) || !std::isfinite(obj.y1) || !std::isfinite(obj.x2) ||
                !std::isfinite(obj.y2) || std::abs(static_cast<double>(obj.x1) * scale_x) >= int_bound ||
                std::abs(static_cast<double>(obj.y1) * scale_y) >= int_bound ||
                std::abs(static_cast<double>(obj.x2) * scale_x) >= int_bound ||
                std::abs(static_cast<double>(obj.y2) * scale_y) >= int_bound)
                continue;
            obj.infos.push_back({p[4], 0, person_label});
            for (size_t k = 0; k < names.size(); ++k)
                obj.infos.push_back({p[kPersonAttributeDetectionColumns + k], static_cast<int>(k), names[k]});
            obj = resize ? UndoDetectorResize(std::move(obj), image, region)
                         : AdjustSize(obj, net_input_size, image, 2);
            objects.push_back(std::move(obj));
        }
        detects.push_back(std::move(objects));
    }
    return Status{COSMO_NN_OK};
}

Status NetUtils::ParseClassificationOutput(const std::vector<std::shared_ptr<Blob>>& blobs,
                                           std::vector<int>& selected_indcies,
                                           const std::vector<std::string>& selected_label,
                                           std::vector<std::vector<ObjectInfoV1>>& outputs) {
    auto blob_count = blobs.size();
    if (blob_count != 1 || !blobs[0])
        return Status(COSMO_NN_ERR_INVALID_INPUT, "Only support single output");

    auto blob          = blobs.at(0);
    auto blob_desc     = blob->GetBlobDesc();
    auto blob_dims     = blob_desc.dims;
    const size_t n_dim = blob_dims.size();
    if ((n_dim != 2 && n_dim != 3) || blob_desc.data_type != DATA_TYPE_FLOAT ||
        std::any_of(blob_dims.begin(), blob_dims.end(), [](int dim) { return dim <= 0; }) ||
        DimsVectorUtils::Count(blob_dims) <= 0 || (n_dim == 3 && blob_dims[1] != 2))
        return Status(COSMO_NN_ERR_INVALID_INPUT, "Invalid classification output shape or type");
    if (selected_indcies.size() != selected_label.size() ||
        std::any_of(selected_indcies.begin(), selected_indcies.end(), [](int index) { return index < 0; }))
        return Status(COSMO_NN_ERR_INVALID_INPUT, "Invalid classification labels");
    if (n_dim == 2 && std::any_of(selected_indcies.begin(), selected_indcies.end(),
                                  [&blob_dims](int index) { return index >= blob_dims[1]; }))
        return Status(COSMO_NN_ERR_INVALID_INPUT, "Classification label exceeds output size");
    auto blob_handle = blob->GetHandle();
    if (!blob_handle.base)
        return Status(COSMO_NN_ERR_INVALID_INPUT, "Classification output buffer is null");
    const auto* blob_ptr    = reinterpret_cast<const float*>(blob_handle.base);
    const int current_batch = blob_dims[0];
    std::vector<std::vector<ObjectInfoV1>> staged;
    staged.reserve(static_cast<size_t>(current_batch));

    if (n_dim == 2) {
        const int c = blob_dims.at(1);
        for (int i = 0; i < current_batch; i++) {
            ObjectInfoV1 obj_info;
            for (size_t k = 0; k < selected_indcies.size(); k++) {
                auto selected_idx = selected_indcies.at(k);
                if (!std::isfinite(blob_ptr[selected_idx]))
                    return Status(COSMO_NN_ERR_INVALID_INPUT, "Invalid classification confidence");

                ClassifyInfo info;
                info.class_id   = selected_idx;
                info.confidence = blob_ptr[selected_idx];
                info.class_name = selected_label.at(k);

                obj_info.infos.push_back(info);
            }

            blob_ptr += c;

            std::vector<ObjectInfoV1> image_obj_infos = {obj_info};
            staged.push_back(std::move(image_obj_infos));
        }
    } else if (n_dim == 3) {  // split_arg_max
        const int c = blob_dims.at(2);
        const int h = blob_dims.at(1);

        auto selected_indcies_begin = selected_indcies.begin();
        auto selected_indcies_end   = selected_indcies.end();
        for (int i = 0; i < current_batch; i++) {
            ObjectInfoV1 obj_info;
            for (int k = 0; k < c; k++) {
                const float raw_index = blob_ptr[k];
                if (!std::isfinite(raw_index) || raw_index < 0 ||
                    static_cast<double>(raw_index) > std::numeric_limits<int>::max() ||
                    std::trunc(raw_index) != raw_index)
                    return Status(COSMO_NN_ERR_INVALID_INPUT, "Invalid split classification index");
                int index = static_cast<int>(raw_index);
                auto iter = std::find(selected_indcies_begin, selected_indcies_end, index);
                if (iter == selected_indcies_end)
                    continue;

                float score = blob_ptr[k + c];
                if (!std::isfinite(score))
                    return Status(COSMO_NN_ERR_INVALID_INPUT, "Invalid classification confidence");

                ClassifyInfo info;
                info.class_id   = index;
                info.confidence = score;
                info.class_name = selected_label.at(std::distance(selected_indcies_begin, iter));

                obj_info.infos.push_back(info);
            }

            blob_ptr += h * c;

            std::vector<ObjectInfoV1> image_obj_infos = {obj_info};
            staged.push_back(std::move(image_obj_infos));
        }
    }

    outputs.insert(outputs.end(), std::make_move_iterator(staged.begin()),
                   std::make_move_iterator(staged.end()));
    return Status{COSMO_NN_OK};
}

Status NetUtils::ParseKeypointOutput(const std::vector<std::shared_ptr<Blob>>& blobs,
                                     const std::vector<Rect>& rects,
                                     std::vector<std::vector<ObjectInfoV1>>& outputs, size_t max_batch,
                                     bool allow_fixed_padding) {
    if (blobs.size() != 1 || !blobs[0])
        return Status(COSMO_NN_ERR_INVALID_INPUT, "Keypoints require a single output tensor");
    const auto& desc = blobs[0]->GetBlobDesc();
    if (desc.data_type != DATA_TYPE_FLOAT || desc.dims.size() < 2 || desc.dims[0] <= 0 || desc.dims[1] <= 0 ||
        desc.dims[1] % 2 != 0 || DimsVectorUtils::Count(desc.dims) <= 0 ||
        !std::all_of(desc.dims.begin() + 2, desc.dims.end(), [](int dim) { return dim == 1; }))
        return Status(COSMO_NN_ERR_INVALID_INPUT, "Invalid keypoints output shape or type");
    const auto* data = static_cast<const unsigned char*>(blobs[0]->GetHandle().base);
    if (!data)
        return Status(COSMO_NN_ERR_INVALID_INPUT, "Keypoints output buffer is null");
    const auto physical_batch = static_cast<size_t>(desc.dims[0]);
    const auto actual_batch   = rects.size();
    if (!actual_batch || (physical_batch != actual_batch &&
                          !(allow_fixed_padding && actual_batch < max_batch && physical_batch == max_batch)))
        return Status(COSMO_NN_ERR_INVALID_INPUT, "Keypoints output count does not match ROI count");

    const auto row_size = static_cast<size_t>(desc.dims[1]);
    std::vector<std::vector<ObjectInfoV1>> staged;
    staged.reserve(actual_batch);
    for (size_t i = 0; i < actual_batch; ++i) {
        const auto& rect = rects[i];
        if (rect.width <= 0 || rect.height <= 0)
            return Status(COSMO_NN_ERR_INVALID_INPUT, "Invalid keypoints ROI dimensions");
        ObjectInfoV1 object;
        const auto* row = data + i * row_size * sizeof(float);
        for (size_t j = 0; j < row_size; j += 2) {
            float coordinates[2];
            std::memcpy(coordinates, row + j * sizeof(float), sizeof(coordinates));
            if (!std::isfinite(coordinates[0]) || !std::isfinite(coordinates[1]))
                return Status(COSMO_NN_ERR_INVALID_INPUT, "Nonfinite keypoints output");
            // Preserve the existing float coordinate calculation while ensuring
            // later conversion to integer pixels is defined.
            const float px = rect.x + coordinates[0] * rect.width;
            const float py = rect.y + coordinates[1] * rect.height;
            if (!std::isfinite(px) || !std::isfinite(py) ||
                static_cast<double>(px) < std::numeric_limits<int>::min() ||
                static_cast<double>(px) > std::numeric_limits<int>::max() ||
                static_cast<double>(py) < std::numeric_limits<int>::min() ||
                static_cast<double>(py) > std::numeric_limits<int>::max())
                return Status(COSMO_NN_ERR_INVALID_INPUT, "Keypoints coordinates exceed integer range");
            object.key_points.emplace_back(px, py);
        }
        staged.push_back({std::move(object)});
    }
    outputs.insert(outputs.end(), std::make_move_iterator(staged.begin()),
                   std::make_move_iterator(staged.end()));
    return Status{COSMO_NN_OK};
}

std::string NetUtils::TokenizerDecode(void* handle, std::vector<int>& ids) {
    bool skip_special_token = false;
    tokenizers_decode(handle, reinterpret_cast<const uint32_t*>(ids.data()), ids.size(),
                      static_cast<int>(skip_special_token));
    const char* data;
    size_t len;
    tokenizers_get_decode_str(handle, &data, &len);
    return std::string(data, len);
}

namespace {

    template <typename Tokenizer>
    bool IsDinoSpecialToken(const Tokenizer* tokenizer, int id) {
        if (!tokenizer)
            return id == 0 || id == 101 || id == 102;
        const auto found = tokenizer->idx2token.find(id);
        if (found == tokenizer->idx2token.end())
            return true;
        const auto& token = found->second;
        return token == "[PAD]" || token == "[CLS]" || token == "[SEP]" || token == "[MASK]";
    }

    bool DinoTokenNeedsSpace(const std::string& token) {
        if (token.empty())
            return false;
        const unsigned char first = static_cast<unsigned char>(token.front());
        return first >= 128U || std::ispunct(first) == 0;
    }

    template <typename Tokenizer>
    std::string DecodeDinoWordPieces(const Tokenizer* tokenizer, const std::vector<int>& ids) {
        if (!tokenizer)
            return {};
        std::string phrase;
        for (const int id : ids) {
            if (IsDinoSpecialToken(tokenizer, id))
                continue;
            const auto found = tokenizer->idx2token.find(id);
            if (found == tokenizer->idx2token.end())
                continue;
            const auto& token = found->second;
            if (token.rfind("##", 0) == 0) {
                phrase += token.substr(2);
            } else {
                if (!phrase.empty() && DinoTokenNeedsSpace(token))
                    phrase.push_back(' ');
                phrase += token;
            }
        }
        return phrase;
    }

}  // namespace

Status NetUtils::ParseDINOOutput(const std::vector<std::shared_ptr<Blob>>& blobs, void* tokenizer_handle,
                                 const std::vector<Size>& input_sizes,
                                 const std::vector<int>& padding_input_ids, float text_threshold,
                                 float box_threshold, std::vector<std::vector<ObjectInfoV1>>& detects) {
    detects.clear();
    if (blobs.size() < 2 || !blobs[0] || !blobs[1])
        return Status(COSMO_NN_ERR_PARAM, "GroundingDINO output requires logits and boxes");
    if (!std::isfinite(text_threshold) || !std::isfinite(box_threshold) || text_threshold < 0.0f ||
        text_threshold > 1.0f || box_threshold < 0.0f || box_threshold > 1.0f) {
        return Status(COSMO_NN_ERR_PARAM, "GroundingDINO thresholds must be finite values in [0,1]");
    }
    auto logits = blobs.at(0);
    auto box    = blobs.at(1);

    const auto logits_desc  = logits->GetBlobDesc();
    const auto boxes_desc   = box->GetBlobDesc();
    const auto& logits_dims = logits_desc.dims;
    const auto& boxes_dims  = boxes_desc.dims;
    if (logits_desc.data_type != DATA_TYPE_FLOAT || boxes_desc.data_type != DATA_TYPE_FLOAT ||
        logits_dims.size() != 3 || boxes_dims.size() != 3 || logits_dims.at(0) <= 0 ||
        logits_dims.at(1) <= 0 || logits_dims.at(2) <= 2 || boxes_dims.at(0) != logits_dims.at(0) ||
        boxes_dims.at(1) != logits_dims.at(1) || boxes_dims.at(2) != 4) {
        return Status(COSMO_NN_ERR_PARAM, "GroundingDINO output tensor contract mismatch");
    }
    const int batch = logits_dims.at(0);
    const int h     = logits_dims.at(1);
    const int w     = logits_dims.at(2);
    if (input_sizes.size() < static_cast<std::size_t>(batch) ||
        padding_input_ids.size() < static_cast<std::size_t>(w)) {
        return Status(COSMO_NN_ERR_PARAM, "GroundingDINO parse metadata does not match output tensors");
    }
    auto logits_data = reinterpret_cast<float*>(logits->GetHandle().base);
    auto boxes_data  = reinterpret_cast<float*>(box->GetHandle().base);
    if (!logits_data || !boxes_data)
        return Status(COSMO_NN_ERR_PARAM, "GroundingDINO output buffer is null");

    for (int batch_index = 0; batch_index < batch; ++batch_index) {
        std::vector<ObjectInfoV1> objects;
        const auto size = input_sizes.at(static_cast<std::size_t>(batch_index));
        if (size.width <= 0 || size.height <= 0)
            return Status(COSMO_NN_ERR_PARAM, "GroundingDINO input size is invalid");
        for (int query = 0; query < h; ++query) {
            const auto* logit_data = logits_data + (batch_index * h + query) * w;
            const auto* box_data   = boxes_data + (batch_index * h + query) * 4;
            float score            = -std::numeric_limits<float>::infinity();
            for (int token_index = 0; token_index < w; ++token_index)
                score = std::max(score, logit_data[token_index]);
            if (!std::isfinite(score) || score <= box_threshold)
                continue;

            std::vector<int> ids;
            for (int token_index = 1; token_index < w; ++token_index) {
                if (logit_data[token_index] <= text_threshold)
                    continue;
                const int token_id = padding_input_ids.at(static_cast<std::size_t>(token_index));
#ifdef COSMO_NN_USE_HOST_BACKEND
                auto* tokenizer = reinterpret_cast<CpuTokenizer*>(tokenizer_handle);
#else
                const auto* tokenizer = static_cast<const SophonTokenizer*>(tokenizer_handle);
#endif
                if (!IsDinoSpecialToken(tokenizer, token_id))
                    ids.push_back(token_id);
            }
            if (ids.empty())
                continue;

#ifdef COSMO_NN_USE_HOST_BACKEND
            auto* tokenizer = reinterpret_cast<CpuTokenizer*>(tokenizer_handle);
#else
            const auto* tokenizer = static_cast<const SophonTokenizer*>(tokenizer_handle);
#endif
            std::string phrase = DecodeDinoWordPieces(tokenizer, ids);
            if (phrase.empty())
                continue;

            const float cx     = Clamp(box_data[0], 0.f, 1.f);
            const float cy     = Clamp(box_data[1], 0.f, 1.f);
            const float width  = Clamp(box_data[2], 0.f, 1.f);
            const float height = Clamp(box_data[3], 0.f, 1.f);
            ObjectInfoV1 object;
            object.x1 = Clamp(size.width * (cx - width / 2.0f), 0.f, static_cast<float>(size.width - 1));
            object.x2 = Clamp(size.width * (cx + width / 2.0f), 0.f, static_cast<float>(size.width - 1));
            object.y1 = Clamp(size.height * (cy - height / 2.0f), 0.f, static_cast<float>(size.height - 1));
            object.y2 = Clamp(size.height * (cy + height / 2.0f), 0.f, static_cast<float>(size.height - 1));

            ClassifyInfo info;
            info.confidence = score;
            info.class_name = std::move(phrase);
            object.infos.push_back(std::move(info));
            objects.push_back(std::move(object));
        }
        detects.push_back(std::move(objects));
    }
    return Status{COSMO_NN_OK};
}

Status NetUtils::GetImageSize(const DimsVector& dims, DataFormat layout, Size& size) {
    if (dims.size() != 4)
        return Status(COSMO_NN_ERR_PARAM, "dims size must be 4");

    if (layout == DATA_FORMAT_NCHW) {
        size.width  = dims.at(3);
        size.height = dims.at(2);
    } else if (layout == DATA_FORMAT_NHWC) {
        size.width  = dims.at(2);
        size.height = dims.at(1);
    } else {
        return Status(COSMO_NN_ERR_PARAM, "GetImageSize: unsupported layout");
    }
    return Status{COSMO_NN_OK};
}

void NetUtils::CalculateWarpAffineMatrix(const std::vector<std::pair<float, float>>& src_points,
                                         const std::vector<std::pair<float, float>>& dst_points,
                                         std::vector<float>& matrix) {
    Eigen::Matrix<float, 8, 6> A;
    Eigen::Matrix<float, 8, 1> B;
    // cppcheck-suppress constStatement
    A << src_points.at(0).first, src_points.at(0).second, 1, 0, 0, 0, 0, 0, 0, src_points.at(0).first,
        src_points.at(0).second, 1, src_points.at(1).first, src_points.at(1).second, 1, 0, 0, 0, 0, 0, 0,
        src_points.at(1).first, src_points.at(1).second, 1, src_points.at(2).first, src_points.at(2).second,
        1, 0, 0, 0, 0, 0, 0, src_points.at(2).first, src_points.at(2).second, 1, src_points.at(3).first,
        src_points.at(3).second, 1, 0, 0, 0, 0, 0, 0, src_points.at(3).first, src_points.at(3).second, 1;

    B << dst_points.at(0).first, dst_points.at(0).second, dst_points.at(1).first, dst_points.at(1).second,
        dst_points.at(2).first, dst_points.at(2).second, dst_points.at(3).first, dst_points.at(3).second;

    Eigen::Matrix<float, 6, 1> X = A.colPivHouseholderQr().solve(B);
    matrix.clear();
    for (int i = 0; i < 6; i++) {
        matrix.push_back(X(i));
    }
}

void NetUtils::WarpAffineMatrixInverse(const std::vector<float>& matrix, std::vector<float>& inverse) {
    auto m00 = matrix.at(0);
    auto m01 = matrix.at(1);
    auto m02 = matrix.at(2);
    auto m10 = matrix.at(3);
    auto m11 = matrix.at(4);
    auto m12 = matrix.at(5);

    // Inverse transform matrix
    float D   = m00 * m11 - m01 * m10;
    D         = D != 0 ? 1. / D : 0;
    float A11 = m11 * D;
    float A22 = m00 * D;
    float A12 = -m01 * D;
    float A21 = -m10 * D;

    float B1 = -A11 * m02 - A12 * m12;
    float B2 = -A21 * m02 - A22 * m12;

    inverse.clear();
    inverse = {A11, A12, B1, A21, A22, B2};
}

void NetUtils::MaskScale(uint8_t* src, size_t src_width, size_t src_height, uint8_t* dst, size_t dst_width,
                         size_t dst_height, int channel) {
    float scale_x = src_width * 1.0 / dst_width;
    float scale_y = src_height * 1.0 / dst_height;

    size_t src_s = src_width * src_height;
    size_t dst_s = dst_width * dst_height;
    for (size_t c = 0; c < channel; c++) {
        const auto* src_c = src + c * src_s;
        auto dst_c        = dst + c * dst_s;

        for (size_t i = 0; i < dst_height; i++) {
            float y  = i * scale_y;
            int y0   = static_cast<int>(y);
            float dy = y - y0;
            int yi   = y0;
            if (dy >= 0.5) {
                yi = std::min(y0 + 1, (int)src_height - 1);
            }

            for (size_t j = 0; j < dst_width; j++) {
                float x  = j * scale_x;
                int x0   = static_cast<int>(x);
                float dx = x - x0;
                int xi   = x0;
                if (dx >= 0.5) {
                    xi = std::min(x0 + 1, (int)src_width - 1);
                }

                dst_c[i * dst_width + j] = src_c[yi * src_width + xi];
            }
        }
    }
}

Status NetUtils::WarpAffine(std::shared_ptr<Blob> blob,
                            const std::vector<std::pair<float, float>>& src_points,
                            std::shared_ptr<Blob>& out_blob, float x_scale, float y_scale) {
    if (src_points.size() != 4)
        return Status(COSMO_NN_ERR_INVALID_INPUT, "src_points and dst_points size must be 4");

    auto in_desc  = blob->GetBlobDesc();
    auto out_desc = out_blob->GetBlobDesc();
    if (!(ImageFormatIsRGB(in_desc.image_format) || ImageFormatIsBGR(in_desc.image_format) ||
          ImageFormatIsYUV(in_desc.image_format)))
        return Status(COSMO_NN_ERR_INVALID_INPUT, "in image format not support");

    if (!(ImageFormatIsRGB(out_desc.image_format) || ImageFormatIsBGR(out_desc.image_format) ||
          ImageFormatIsYUV(in_desc.image_format)))
        return Status(COSMO_NN_ERR_INVALID_INPUT, "out image format not support");

    Size in_size, out_size;
    RETURN_ON_FAIL(GetImageSize(in_desc.dims, in_desc.data_format, in_size));
    RETURN_ON_FAIL(GetImageSize(out_desc.dims, out_desc.data_format, out_size));

    std::vector<std::pair<float, float>> dst_points = {
        {x_scale * out_size.width, y_scale * out_size.height},
        {x_scale * out_size.width, out_size.height * (1 - y_scale)},
        {out_size.width * (1 - x_scale), out_size.height * (1 - y_scale)},
        {out_size.width * (1 - x_scale), y_scale * out_size.height}};

    std::vector<float> matrix, invert;
    CalculateWarpAffineMatrix(src_points, dst_points, matrix);
    WarpAffineMatrixInverse(matrix, invert);

    // Preserve deferred handle materialization on every backend.
    const auto in_handle  = blob->GetHandle();
    const auto out_handle = out_blob->GetHandle();
    (void)in_handle;
    (void)out_handle;

#ifdef COSMO_NN_USE_SOPHON_BACKEND
    const int in_w = in_size.width, in_h = in_size.height;
    const int out_w = out_size.width, out_h = out_size.height;
    bm_handle_t pbmhandle;
    int ret = bm_dev_request(&pbmhandle, 0);
    if (in_desc.device_type != DeviceType::DEVICE_SOPHON_TPU) {
        bm_dev_free(pbmhandle);
        return Status(COSMO_NN_ERR_INVALID_INPUT, "in device type not support");
    }
    if (out_desc.device_type != DeviceType::DEVICE_SOPHON_TPU) {
        bm_dev_free(pbmhandle);
        return Status(COSMO_NN_ERR_INVALID_INPUT, "out device type not support");
    }

    bm_device_mem_t* src_dev_mem = reinterpret_cast<bm_device_mem_t*>(in_handle.base);
    bm_device_mem_t* dst_dev_mem = reinterpret_cast<bm_device_mem_t*>(out_handle.base);

    bm_image src_image;
    ret = bm_image_create(pbmhandle, in_h, in_w, FORMAT_BGR_PACKED, DATA_TYPE_EXT_1N_BYTE, &src_image);
    if (ret != BM_SUCCESS) {
        bm_dev_free(pbmhandle);
        return Status(COSMO_NN_ERR_SOPHON_BMIMAGE_CREAT_FAILED, "bm_image creat failed.");
    }
    ret = bm_image_attach(src_image, src_dev_mem);
    if (ret != BM_SUCCESS) {
#ifdef COSMO_NN_SOPHON_1684X
        bm_image_destroy(src_image);
#else
        bm_image_destroy(&src_image);
#endif
        bm_dev_free(pbmhandle);
        return Status(COSMO_NN_ERR_SOPHON_ATTACH_FAILED, "bm_image attach failed.");
    }

    bm_image input_image;
    bm_image_create(pbmhandle, in_h, in_w, FORMAT_BGR_PLANAR, DATA_TYPE_EXT_1N_BYTE, &input_image);
    bm_image_alloc_dev_mem(input_image, 1);
    bmcv_rect_t crop_rect = {0, 0, (unsigned int)in_w, (unsigned int)in_h};
    bmcv_image_vpp_convert(pbmhandle, 1, src_image, &input_image, &crop_rect);

    bm_image affine_image;
    bm_image_create(pbmhandle, out_h, out_w, FORMAT_BGR_PLANAR, DATA_TYPE_EXT_1N_BYTE, &affine_image);
    bm_image_alloc_dev_mem(affine_image, 1);

    bmcv_affine_image_matrix matrix_image[4];
    bmcv_affine_matrix s_matrix;
    memcpy(s_matrix.m, invert.data(), 6 * sizeof(float));
    matrix_image[0].matrix_num = 1;
    matrix_image[0].matrix     = &s_matrix;

    ret = bmcv_image_warp_affine(pbmhandle, 1, matrix_image, &input_image, &affine_image);
    if (ret != BM_SUCCESS) {
        bm_image_detach(src_image);
#ifdef COSMO_NN_SOPHON_1684X
        bm_image_destroy(input_image);
        bm_image_destroy(src_image);
        bm_image_destroy(affine_image);
#else
        bm_image_destroy(&input_image);
        bm_image_destroy(&src_image);
        bm_image_destroy(&affine_image);
#endif
        bm_dev_free(pbmhandle);
        return Status(COSMO_NN_ERR_SOPHON_INFER_ERR, "bm_image warp affine failed.");
    }

    bm_image bgr_packed_image;
    bm_image_create(pbmhandle, out_h, out_w, FORMAT_BGR_PACKED, DATA_TYPE_EXT_1N_BYTE, &bgr_packed_image);
    unsigned long long mem_addr = bm_mem_get_device_addr(*dst_dev_mem);
    int size                    = out_w * out_h;
    bm_device_mem_t addr[3];
    addr[0] = bm_mem_from_device(mem_addr, size);
    addr[1] = bm_mem_from_device((unsigned long long)((uint8_t*)mem_addr + size), size);
    addr[2] = bm_mem_from_device((unsigned long long)((uint8_t*)mem_addr + 2 * size), size);
    bm_image_attach(bgr_packed_image, addr);
    bmcv_image_storage_convert(pbmhandle, 1, &affine_image, &bgr_packed_image);

    bm_image_detach(src_image);
    bm_image_detach(bgr_packed_image);
#ifdef COSMO_NN_SOPHON_1684X
    bm_image_destroy(input_image);
    bm_image_destroy(src_image);
    bm_image_destroy(affine_image);
    bm_image_destroy(bgr_packed_image);
#else
    bm_image_destroy(&input_image);
    bm_image_destroy(&src_image);
    bm_image_destroy(&affine_image);
    bm_image_destroy(&bgr_packed_image);
#endif
    bm_dev_free(pbmhandle);
#endif

    return Status{COSMO_NN_OK};
}

}  // namespace cosmo::nn
