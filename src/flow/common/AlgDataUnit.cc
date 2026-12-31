// AlgDataUnit — Asynchronous Queue - Shim Header

#include "flow/common/AlgDataUnit.h"

#include <memory>

#include "flow/common/AreaLineUtil.h"
#include "util/dto/TaskAreaTypes.h"

namespace cosmo {
DataDetTrackClassifyPtr AlgDataCopyDetTrackData(DataDetTrackClassifyPtr input) {
    if (!input)
        return nullptr;

    return std::make_shared<DataDetTrackClassify>(*input);
}

DataAlarmPtr AlgDataCopyAlarmData(DataAlarmPtr input) {
    if (!input)
        return nullptr;

    return std::make_shared<DataAlarm>(*input);
}

AlgDataPtr AlgDataCopy(AlgDataPtr input) {
    if (!input)
        return nullptr;

    AlgDataPtr algData = std::make_shared<AlgData>();

    algData->dataType         = input->dataType;
    algData->channelId        = input->channelId;
    algData->taskId           = input->taskId;
    algData->visualFrameId    = input->visualFrameId;
    algData->visualDecisions  = input->visualDecisions;
    algData->vlmResults       = input->vlmResults;
    algData->videoHealth      = input->videoHealth;
    algData->bHaveTrack       = input->bHaveTrack;
    algData->bHaveRelated     = input->bHaveRelated;
    algData->bHaveClassify    = input->bHaveClassify;
    algData->bHaveLandmark    = input->bHaveLandmark;
    algData->bHaveLogic       = input->bHaveLogic;
    algData->pictureRules     = input->pictureRules;
    algData->pictureDecisions = input->pictureDecisions;
    algData->pictureDecision  = input->pictureDecision;
    algData->pictureBranch    = input->pictureBranch;
    algData->firstTimePoint   = input->firstTimePoint;

    algData->chanDataOrig            = input->chanDataOrig;
    algData->chanDataDec             = input->chanDataDec;
    algData->alarmPrivacySnapshot    = input->alarmPrivacySnapshot;
    algData->alarmPrivacyUnavailable = input->alarmPrivacyUnavailable;

    algData->legacyDetect.atomicCode  = input->legacyDetect.atomicCode;
    algData->legacyDetect.lables      = input->legacyDetect.lables;
    algData->legacyDetect.atomicCodes = input->legacyDetect.atomicCodes;
    algData->legacyDetect.detRet      = AlgDataCopyDetTrackData(input->legacyDetect.detRet);

    algData->chanDataDetect.atomicCode  = input->chanDataDetect.atomicCode;
    algData->chanDataDetect.lables      = input->chanDataDetect.lables;
    algData->chanDataDetect.atomicCodes = input->chanDataDetect.atomicCodes;
    algData->chanDataDetect.detRet      = AlgDataCopyDetTrackData(input->chanDataDetect.detRet);

    // Uniformly copy all entries in the taskResults map
    for (auto& [type, ptr] : input->taskResults) {
        algData->SetTaskResult(type, AlgDataCopyDetTrackData(ptr));
    }

    algData->taskAiFilter.bInputArea = input->taskAiFilter.bInputArea;
    algData->taskAiFilter.areas      = input->taskAiFilter.areas;
    algData->taskAiFilter.targetRst  = AlgDataCopyDetTrackData(input->taskAiFilter.targetRst);

    algData->taskDataClassifyMultPic.baseFrame = input->taskDataClassifyMultPic.baseFrame;
    algData->taskDataClassifyMultPic.classifyRst =
        AlgDataCopyDetTrackData(input->taskDataClassifyMultPic.classifyRst);

    algData->taskDatarecog = input->taskDatarecog;

    algData->taskDataAlarm.alarmData = AlgDataCopyAlarmData(input->taskDataAlarm.alarmData);

    return algData;
}

std::vector<std::pair<util::Point, util::Point>> GetAreaOsdLines(MsgTaskArea area, int width, int height) {
    return GetAreaLines(area, width, height);
}

std::vector<std::pair<util::Point, util::Point>> GetAreasOsdLines(const std::vector<MsgTaskArea>& areas,
                                                                  int width, int height) {
    std::vector<std::pair<util::Point, util::Point>> lines;
    for (auto& area : areas) {
        auto areaLines = GetAreaOsdLines(area, width, height);
        if (!areaLines.empty())
            lines.insert(lines.end(), areaLines.begin(), areaLines.end());
    }

    return lines;
}

}  // namespace cosmo
