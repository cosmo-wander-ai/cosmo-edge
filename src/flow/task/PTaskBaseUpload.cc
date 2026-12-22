// PTaskBaseUpload.cc — Image upload and detection result handling for PTaskBase.
// Split from PTaskBase.cc to reduce file size (DEBT-007).
// Image processing algorithms (ComputeMaskPolygon, ApplyYuvMask, ApplyBgrMask) are in PTaskBaseImageProc.cc.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iterator>

#include "flow/detect/PDinoDetector.h"
#include "flow/detect/PSamDetector.h"
#include "flow/landmark/PLandmark.h"
#include "flow/qwen3vl/PQwen3VLWorker.h"
#include "flow/recognizer/PRecognizer.h"
#include "flow/task/PTaskBase.h"
#ifdef COSMO_NN_USE_AXERA_BACKEND
#include "flow/task/NativeJfifFacePicture.h"
#include "flow/task/NativeJfifFirePicture.h"
#include "flow/task/NativeJfifPersonPicture.h"
#endif
#include "media/Color.h"
#include "media/PixelFormat.h"
#include "service/ai/VisualDecisionFence.h"
#include "service/detail/ServiceRegistry.h"
#include "service/media/IVideoFrameCodec.h"
#include "service/media/IVideoFrameOSD.h"
#include "service/media/IVideoFrameTransform.h"
#include "service/path/IFileService.h"
#include "util/CipherUtil.h"
#include "util/FileUtil.h"
#include "util/GeometricPos.h"
#include "util/Keys.h"
#include "util/Log.h"
#include "util/PathUtil.h"
#include "util/StringUtil.h"
#include "util/dto/ActionCodes.h"

namespace cosmo {

// Defined in PTaskBaseImageProc.cc
std::vector<MsgPoint> ComputeMaskPolygon(const AiMask& mask);
bool ApplyYuvMask(uint8_t* yuvData, int imgW, int imgH, const AiMask& mask);
bool ApplyBgrMask(uint8_t* bgrData, int imgW, int imgH, const AiMask& mask);

// A picture may contain several judgment nodes. Publish their records together
// while all distinct run fences are held, so no partially stale batch escapes.
static bool PublishVisualAudits(const std::vector<VisualDecisionAudit>& audits,
                                std::vector<nlohmann::json>& output) {
    std::vector<std::shared_ptr<service::VisualDecisionRun>> runs;
    std::vector<nlohmann::json> records;
    for (const auto& audit : audits) {
        if (!audit.run)
            return false;
        runs.push_back(audit.run);
        records.insert(records.end(), audit.records.begin(), audit.records.end());
    }
    const bool published = service::CommitVisualRuns(std::move(runs), [&] { output = std::move(records); });
    for (const auto& audit : audits)
        for (const auto& lease : audit.leases)
            if (lease)
                lease->Seal(published ? "returned" : "cancelled");
    return published;
}

static VideoFramePtr NormalizePicInputForInference(VideoFramePtr frame) {
    if (!VideoFrameValid(frame)) {
        return nullptr;
    }
    auto pixelFormat = frame->GetPixelFormat();
    if (pixelFormat == media::PixelFormat::PIXEL_BGR8 || pixelFormat == media::PixelFormat::PIXEL_RGB8) {
        return frame;
    }
    if (pixelFormat == media::PixelFormat::PIXEL_I420) {
        return service::ServiceRegistry::Instance().Get<service::IVideoFrameTransform>().I4202BGR(frame);
    }
    LOG_WARN("Unsupported picture pixel format for inference: {}", static_cast<int>(pixelFormat));
    return nullptr;
}

void DetTarget2MsgTarget(const AiDetectRstEl& target, MsgPTaskTarget& msgTarget) {
    msgTarget.box.x            = target.box.x;
    msgTarget.box.y            = target.box.y;
    msgTarget.box.width        = target.box.width;
    msgTarget.box.height       = target.box.height;
    msgTarget.oriented_corners = target.oriented_corners;

    msgTarget.bLogicResult = target.bLogicResult;
    for (const auto& attr : target.attrRst)
        msgTarget.attributes.push_back({attr.category, attr.label});
    for (const auto& text : target.ocrRst)
        msgTarget.texts.push_back(text.value);
    if (target.matchInfo.setPicCount >= 0) {
        msgTarget.bHaveMatchInfo         = true;
        msgTarget.matchInfo.setPicCount  = target.matchInfo.setPicCount;
        msgTarget.matchInfo.matchId      = target.matchInfo.match_id;
        msgTarget.matchInfo.matchDegree  = target.matchInfo.match_degree;
        msgTarget.matchInfo.groupId      = target.matchInfo.group_id;
        msgTarget.matchInfo.groupName    = target.matchInfo.group_name;
        msgTarget.matchInfo.matched      = target.matchInfo.matched;
        msgTarget.matchInfo.name         = target.matchInfo.name;
        msgTarget.matchInfo.baseImageUrl = target.matchInfo.base_image_url;
        msgTarget.matchInfo.personId     = target.matchInfo.person_id;
        msgTarget.matchInfo.personCode   = target.matchInfo.person_code;
    }

    MsgAiConfidence confidencedet;
    confidencedet.label      = target.confidence.label;
    confidencedet.confidence = target.confidence.confidence;
    msgTarget.confidence.push_back(confidencedet);

    for (const auto& classifyRst : target.classifyRst) {
        MsgAiConfidence confidence;
        confidence.label      = classifyRst.label;
        confidence.confidence = classifyRst.confidence;
        msgTarget.confidence.push_back(confidence);
    }

    if (target.pictureClassIndex && *target.pictureClassIndex < target.classifyRst.size()) {
        const auto& score        = target.classifyRst[*target.pictureClassIndex];
        msgTarget.classification = MsgAiConfidence{score.label, score.confidence};
    }

    // Extract mask boundary points (Convex Hull Approximation)
    msgTarget.maskPolygon = ComputeMaskPolygon(target.mask);

    // Populate landmark keypoints
    for (const auto& pt : target.landmark.landmark) {
        MsgPoint mp;
        mp.x = pt.x;
        mp.y = pt.y;
        msgTarget.landmark.push_back(mp);
    }

    // Populate featurePreview (first 10 values)
    if (!target.feature.feature.empty()) {
        std::string preview;
        size_t count = std::min(target.feature.feature.size(), size_t(10));
        for (size_t i = 0; i < count; ++i) {
            if (i > 0)
                preview += ",";
            // 6 decimal places
            char buf[32];
            snprintf(buf, sizeof(buf), "%.6f", static_cast<double>(target.feature.feature[i]));
            preview += buf;
        }
        msgTarget.featurePreview = preview;
    }
}

void PTaskBase::UploadImage(const std::vector<uint8_t>& data, const std::string& url,
                            const std::string& sign) {
    std::string messageId = util::GenerateUUID();
    std::string filePath  = cosmo::path::GetRecordJsonPath();
    std::string fileName  = (std::filesystem::path(filePath) / (messageId + "_" + sign + ".jpg")).string();
    auto ret              = util::WriteFile(fileName, data.data(), static_cast<int>(data.size()));
    if (false == ret) {
        LOG_WARN("write image file Failed {}", fileName);
        return;
    }
    std::string bucket = "gaf_commodity";
    service::ServiceRegistry::Instance().Get<service::IFileService>().UploadFile(
        messageId,
        [fileName](const std::string& taskId, bool bFinished, void* /*ptr*/) {
            if (!bFinished) {
                LOG_WARN("{} Upload {} Failed", taskId, fileName);
            } else {
                LOG_INFO("{} Upload {} Success!", taskId, fileName);
                remove(fileName.c_str());
            }
        },
        nullptr, "jpg", fileName, bucket, url);
}

static void DrawDetectionBoxes(const AlgDataPtr& alg_data, const VideoFramePtr& frame) {
    const auto detections = alg_data->chanDataDetect.detRet;
    if (!detections)
        return;

    const media::Color color{255, 0, 0};
    for (const auto& target : detections->targets) {
        if (target.box.width <= 0 || target.box.height <= 0)
            continue;
        auto lines = target.oriented_corners
                         ? GetQuadOsdLines(*target.oriented_corners, frame->GetWidth(), frame->GetHeight())
                         : GetBoxOsdLines(target.box, frame->GetWidth(), frame->GetHeight());
        service::ServiceRegistry::Instance().Get<service::IVideoFrameOSD>().DrawLines(frame, lines, color, 2);
    }
}

static void DrawLandmarkCrosses(const AlgDataPtr& alg_data, const VideoFramePtr& frame) {
    const auto detections = alg_data->chanDataDetect.detRet;
    if (!detections)
        return;

    const media::Color color{0, 255, 0};
    const int width  = frame->GetWidth();
    const int height = frame->GetHeight();
    for (const auto& target : detections->targets) {
        for (const auto& pt : target.landmark.landmark) {
            const int x = static_cast<int>(pt.x);
            const int y = static_cast<int>(pt.y);
            if (x < 2 || x >= width - 2 || y < 2 || y >= height - 2)
                continue;
            std::vector<std::pair<util::Point, util::Point>> lines{{{x - 2, y}, {x + 2, y}},
                                                                   {{x, y - 2}, {x, y + 2}}};
            service::ServiceRegistry::Instance().Get<service::IVideoFrameOSD>().DrawLines(frame, lines, color,
                                                                                          2);
        }
    }
}

static void DrawSegmentationMasks(const AlgDataPtr& alg_data, VideoFramePtr& frame) {
    const auto detections = alg_data->chanDataDetect.detRet;
    if (!detections)
        return;

    bool hasMaskApplied = false;
    int imgW            = frame->GetWidth();
    int imgH            = frame->GetHeight();

    if (frame->GetPixelFormat() == media::PixelFormat::PIXEL_I420 &&
        service::ServiceRegistry::Instance().Get<service::IVideoFrameTransform>().EnsureHostData(frame)) {
        // Sophon path (I420): EnsureHostData copies device→host into GetHostData().
        // CPU path (I420): data lives in GetData() (pool memory), GetHostData() is nullptr.
        uint8_t* yuvData = frame->GetHostData();
        if (!yuvData) {
            yuvData = frame->GetData();  // CPU fallback
        }
        if (yuvData) {
            for (const auto& tgt : detections->targets) {
                if (ApplyYuvMask(yuvData, imgW, imgH, tgt.mask)) {
                    hasMaskApplied = true;
                }
            }
        }
    } else if (frame->GetPixelFormat() == media::PixelFormat::PIXEL_BGR8) {
        // CPU path (BGR8): mask overlay directly on packed BGR data
        uint8_t* bgrData = frame->GetData();
        if (bgrData) {
            for (const auto& tgt : detections->targets) {
                if (ApplyBgrMask(bgrData, imgW, imgH, tgt.mask)) {
                    hasMaskApplied = true;
                }
            }
        }
    }

    // Key: After CPU (Host) memory modification above, since EncodeJpeg
    // defaults to reading from Device memory (YUV->RGB->JPEG via hardware),
    // we must sync the modified YUV data back to Device memory.
    // CopyJpegSrcFrame detects HostData and uses bm_memcpy_s2d_partial
    // to sync it to a new device buffer, returning that new Frame.
    // On CPU backend this is a no-op copy (data is already in host memory).
    if (hasMaskApplied && frame->GetPixelFormat() == media::PixelFormat::PIXEL_I420) {
        frame = service::ServiceRegistry::Instance().Get<service::IVideoFrameOSD>().CopyJpegSrcFrame(frame);
    }
}

void PTaskBase::DetTargetHandFullPicture(AlgDataPtr algData, MsgPTaskDetectPicRecv& /*data*/,
                                         MsgPTaskDetectPicSend& retData) {
    // Original image
    auto origImg = service::ServiceRegistry::Instance().Get<service::IVideoFrameOSD>().CopyJpegSrcFrame(
        algData->chanDataDec.frame);
    if (!origImg) {
        LOG_INFO("{}", "CopyFrame Failed");
        return;
    }

    DrawDetectionBoxes(algData, origImg);
    DrawLandmarkCrosses(algData, origImg);
    DrawSegmentationMasks(algData, origImg);

    auto fullJpeg = service::ServiceRegistry::Instance().Get<service::IVideoFrameCodec>().EncodeJpeg(origImg);

    // Full-scene annotated image
    retData.resData.fullPicture =
        service::ServiceRegistry::Instance().Get<service::IFileService>().GetFileUrl(
            service::FileType::Image);

    // If upload URL is unavailable (e.g. no file server in test env), fall back to Base64 encoding
    if (retData.resData.fullPicture.empty()) {
        retData.resData.fullPicture =
            "data:image/jpeg;base64," + util::EncBase64Ex(fullJpeg.data(), fullJpeg.size());
    } else {
        UploadImage(fullJpeg, retData.resData.fullPicture, "full");
    }
}

namespace {
    std::pair<util::ErrorEnum, VideoFramePtr> DecodePictureInput(MsgPictureInput& input) {
        const int sources = int(!input.imageData.empty() || !input.uploadId.empty()) +
                            int(!input.imageBase64.empty()) + int(!input.imageUrl.empty());
        if (sources != 1 || (!input.uploadId.empty() && input.imageData.empty()))
            return {util::ErrorEnum::InvalidParam, nullptr};
        std::vector<uint8_t> bytes = std::move(input.imageData);
        if (!input.imageBase64.empty())
            bytes = util::DecBase64Vec(input.imageBase64);
        if (!input.imageUrl.empty() &&
            !service::ServiceRegistry::Instance().Get<service::IFileService>().DownloadFile(input.imageUrl,
                                                                                            bytes))
            return {util::ErrorEnum::ImageDownloadFailed, nullptr};
        if (bytes.empty() || bytes.size() > media::kVideoFrameMaxSize)
            return {util::ErrorEnum::ImageContentSizeInvalid, nullptr};
        auto frame = service::ServiceRegistry::Instance().Get<service::IVideoFrameCodec>().DecodeJpeg(bytes);
        frame      = NormalizePicInputForInference(frame);
        if (!VideoFrameValid(frame))
            return {util::ErrorEnum::ImageDecodeFailed, nullptr};
        return {util::ErrorEnum::Success, frame};
    }
}  // namespace

util::ErrorEnum PTaskBase::TaskDetectPic(PTaskElementPtr task, MsgPTaskDetectPicRecv& inData,
                                         MsgPTaskDetectPicSend& retData) {
    if (!task)
        return util::ErrorEnum::NotCreated;
    const bool paired      = std::any_of(task->actions.begin(), task->actions.end(),
                                         [](const auto& e) { return e.action.actionId == PAPairMatch_Code; });
    retData.resData.status = "failed";
    if (paired && !inData.referenceImage.HasInput()) {
        retData.resData.errorSide = "B";
        return util::ErrorEnum::PicturePairInputRequired;
    }
    if (!paired && inData.referenceImage.HasInput())
        return util::ErrorEnum::PicturePairUnexpectedReference;
    MsgPictureInput primary{inData.imageBase64, inData.imageUrl, inData.uploadId,
                            std::move(inData.imageData)};
    if (paired && !primary.HasInput()) {
        retData.resData.errorSide = "A";
        return util::ErrorEnum::PicturePairInputRequired;
    }
#ifdef COSMO_NN_USE_AXERA_BACKEND
    if (nn::axera::jfif_fire_contract::Scene(task->GetAlgId()))
        return native_jfif_picture::Detect(task, primary, inData, retData);
    if (nn::axera::jfif_person_contract::Scene(task->GetAlgId()))
        return native_jfif_person_picture::Detect(task, primary, inData, retData);
    if (nn::axera::jfif_face_contract::Scene(task->GetAlgId()))
        return native_jfif_face_picture::Detect(task, primary, inData, retData);
#endif
    auto [status, frame] = DecodePictureInput(primary);
    if (status != util::ErrorEnum::Success) {
        if (paired)
            retData.resData.errorSide = "A";
        return status;
    }
    auto input               = std::make_shared<AlgData>();
    input->chanDataDec.frame = frame;
    AlgDataPtr peer;
    if (paired) {
        auto [peerStatus, peerFrame] = DecodePictureInput(inData.referenceImage);
        if (peerStatus != util::ErrorEnum::Success) {
            retData.resData.errorSide = "B";
            return peerStatus;
        }
        peer                    = std::make_shared<AlgData>();
        peer->chanDataDec.frame = peerFrame;
    }
    AlgDataPtr rendered, referenceRendered;
    status = ExecutePicture(task, input, inData, retData, rendered, peer, &referenceRendered);
    if (status != util::ErrorEnum::Success)
        return status;
    if (inData.needRetImg && rendered)
        DetTargetHandFullPicture(rendered, inData, retData);
    if (inData.needRetImg && referenceRendered) {
        MsgPTaskDetectPicSend referenceResponse;
        DetTargetHandFullPicture(referenceRendered, inData, referenceResponse);
        retData.resData.referencePicture = referenceResponse.resData.fullPicture;
    }
    if (rendered && !PublishVisualAudits(rendered->visualDecisions, retData.resData.visualJudgments)) {
        retData.resData.visualJudgments.clear();
        retData.resData.status = "failed";
        retData.resData.outputs.clear();
        retData.resData.targetList.clear();
        retData.resData.areaList.clear();
        return util::ErrorEnum::ActionStop;
    }
    return util::ErrorEnum::Success;
}

}  // namespace cosmo
