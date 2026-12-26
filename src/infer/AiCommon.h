// AiCommon.h — Common AI detection/tracking/classification data types.
#pragma once

#include <array>
#include <optional>

#include "media/VideoFrame.h"
#include "util/AiTypes.h"
#include "util/DetectionGeometry.h"

namespace cosmo {

struct AiDetectBestEl {
    bool bActive{false};                          // Whether a best snapshot exists
    float bestQuality{-1.0};                      // Best quality score
    util::Box box;                                // Best target position
    VideoFramePtr bestFrame;                      // Best snapshot frame
    std::vector<AiTargetAnnotation> annotations;  // Frozen with bestFrame, never borrowed from a later frame.
};

struct AiDetectRelatedEl {
    bool bActive{false};  // Whether a face was detected in the body
    AiConfidence confidence;
    util::Box box;
    std::vector<AiConfidence> classifyRst;
    std::vector<AiTargetAnnotation> alarmAnnotations;
    AiLandmarkData landmark;  // Landmark from box or relatedEl
    AiFeature feature;        // Feature vector for face matching
};

// Detection / tracking / classification result
struct AiDetectRstEl {
    util::Box box;
    // Optional measured geometry in source-image pixels; box remains its AABB.
    std::optional<util::Quad> oriented_corners;
    util::Box scaleBox;    // Box after padding/scaling
    std::string targetId;  // Target ID — globally unique, used for target association
    util::Point point;
    size_t frameIndex{0};
    size_t streamIndex{0};
    float hwRatio{0.0};           // Height-to-width ratio
    float hwRatioVariation{0.0};  // Height-to-width ratio variation
    AiConfidence confidence;

    int classId{-1};
    int trackId{-1};
    std::string trackIdInfo;  // Globally unique tracking UUID
    AITrackingStatus trackStatus{AITrackingStatus::UNKNOW};
    AIMotionState motionStatus{AIMotionState::UNCERTAIN};
    AIShapeChangeState shapeChangeStatus{AIShapeChangeState::UNCERTAIN};

    std::string algCode{};
    bool bFilter{false};
    bool bForceClassify{false};
    bool bLogicResult{false};  // Sensitivity judgement basis
    std::string filterDesc{};
    AIFilterType filterType{AIFilterType::None};
    std::vector<AiConfidence> classifyRst;
    std::vector<AiTargetAnnotation> alarmAnnotations;  // Measured outputs of successful positive rule leaves.
    std::optional<size_t> pictureClassIndex;           // Selected score in classifyRst for picture output.
    bool hasJointPersonAttributes{false};              // Scores measured with the current person detection.
    std::vector<AiAttribute> attrRst;                  // Attribute results
    std::vector<AiOcrValue> ocrRst;                    // OCR results
    TargetAreaSign areaSign;
    TargetPosition targetPos{TargetPosition::kBottom};
    std::vector<int> groupTargets;              // Group target trackIds
    AiDetectRelatedEl relatedEl;                // Related target info (e.g. body-face)
    std::vector<AiDetectRelatedEl> relatedEls;  // Related targets — multi-target association
    std::vector<AiDetectRelatedEl> subs;        // Associated targets
    AiDetectBestEl bestEl;
    AiLandmarkData landmark;  // Landmark from box or relatedEl
    AiFeature feature;        // Feature vector for face matching

    AiMask mask;  // Segmentation result

    AiDetectMatchHighScoreInfo matchInfo;  // Highest-score match info during comparison
    // Before integer conversion. Only for generating a verifier crop at detection time.
    std::optional<std::array<float, 4>> detector_xyxy;
};

using AiDetectRstElPtr = std::shared_ptr<AiDetectRstEl>;

// Group target
struct AiGroupEl {
    int groupId{-1};
    std::string groupIdInfo;
    bool bLogicResult{false};
    AiDetectRstEl genTarget;
    std::vector<AiDetectRstEl> srcTargets;
};
using AiGroupElPtr = std::shared_ptr<AiGroupEl>;

bool GetFaceAngle(const std::vector<AiConfidence>& classifyRst, AiConfidence& faceAngle);
bool GetFaceQuality(const std::vector<AiConfidence>& classifyRst, AiConfidence& faceAngle);
bool GetFaceAngleType(const AiConfidence& faceAngle, FaceAngle& angle);

bool GetPedQuality(const std::vector<AiConfidence>& classifyRst, AiConfidence& pedQuality);

std::string GetTrackStatus(AITrackingStatus status);
std::string GetMotionStatus(AIMotionState status);
std::string GetShapeChangeStatus(AIShapeChangeState status);

bool AreaInAreas(const std::vector<TargetAreaUnit>& areas, const TargetAreaUnit& area);
bool areaIdInAreaUnits(const std::vector<TargetAreaUnit>& areas, const std::string& area);

// Validate license plate after OCR recognition
bool ValidatePlate(const std::string& input, std::string& output, size_t& wordSize);

std::string GBVehicleType(const std::vector<AiAttribute>& attrRst);
GBVehicleColorType GBVehicleColor(const std::vector<AiAttribute>& attrRst);
GBVehicleDirectionType GBVehicleDirection(const std::vector<AiAttribute>& attrRst);

}  // namespace cosmo
