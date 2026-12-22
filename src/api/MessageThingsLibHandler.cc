// MessageThingsLibHandler — Message Things Lib Handler implementation.

#include "api/MessageThingsLibHandler.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

#include "api/StagedImageInput.h"
#include "db/TransactionGuard.h"
#include "media/VideoFrame.h"
#include "service/camera/ICameraTaskConfig.h"
#include "service/detail/ServiceRegistry.h"
#include "service/face/IArticlesReidDaoService.h"
#include "service/media/IVideoFrameCodec.h"
#include "service/media/IVideoFrameTransform.h"
#include "util/CipherUtil.h"
#include "util/ErrorCode.h"
#include "util/FileUtil.h"
#include "util/Keys.h"
#include "util/PathUtil.h"
#include "util/StringUtil.h"
#include "util/UuidUtil.h"

namespace cosmo {

namespace {

    // Build web-accessible URL from a photo directory and relative filename.
    std::string BuildThingsPictureUrl(const std::string& relative_path) {
        if (relative_path.empty() || relative_path[0] == '/') {
            return relative_path;
        }
        return cosmo::path::GetWebDir(
            (std::filesystem::path(cosmo::path::GetArticlesReidLibPhotoDir()) / relative_path).string());
    }

}  // namespace

MessageThingsLibHandler::MessageThingsLibHandler(service::IArticlesReidDaoService& dao_svc,
                                                 service::ICameraTaskConfig& camera_task_config,
                                                 service::IVideoFrameCodec& video_codec)
    : dao_svc_(dao_svc), camera_task_config_(camera_task_config), video_codec_(video_codec) {}

ThingsLib::MsgModifyThingsLibSend MessageThingsLibHandler::Handle(ThingsLib::MsgModifyThingsLibRecv&& data,
                                                                  std::error_condition& errc) {
    ThingsLib::MsgModifyThingsLibSend ret{};
    switch (static_cast<Operation>(data.thingsLibOperation)) {
        case Operation::Add: {
            if (data.thingsLib.name.empty()) {
                throw util::ErrorMessage(util::ErrorEnum::ParameterException);
            }
            data.thingsLib.id = util::GenerateUUID();
            db::LibInfo info{data.thingsLib.id, data.thingsLib.name, data.thingsLib.type,
                             data.thingsLib.threshold, data.thingsLib.maxThingsNumber};
            db::TransactionGuard guard(dao_svc_);
            if (!dao_svc_.AddArticlesReidLib(info)) {
                throw util::ErrorMessage(util::ErrorEnum::DatabaseFailed);
            }
            guard.Commit();
            ret.resData.thingsLibId = data.thingsLib.id;
            break;
        }
        case Operation::Update: {
            db::LibInfo info{data.thingsLib.id, data.thingsLib.name, data.thingsLib.type,
                             data.thingsLib.threshold, data.thingsLib.maxThingsNumber};
            db::TransactionGuard guard(dao_svc_);
            if (!dao_svc_.UpdateArticlesReidLib(info)) {
                throw util::ErrorMessage(util::ErrorEnum::DatabaseFailed);
            }
            guard.Commit();
            ret.resData.thingsLibId = data.thingsLib.id;
            break;
        }
        default:
            errc = util::ErrorEnum::UnknownOperation;
            break;
    }
    return ret;
}

ThingsLib::MsgDeleteThingsLibSend MessageThingsLibHandler::Handle(ThingsLib::MsgDeleteThingsLibRecv&& data,
                                                                  std::error_condition& /*errc*/) {
    ThingsLib::MsgDeleteThingsLibSend ret{};
    auto libraryLock = camera_task_config_.LockLibraryDeletion();
    for (const auto& id : data.thingsLibIdList) {
        const auto inUse = camera_task_config_.LibraryInUse(key::target::PARAM_COMMODITY_SET, id.ToString());
        if (inUse || !dao_svc_.RemoveArticlesReidLib(id.ToString())) {
            const auto error = inUse ? util::ErrorEnum::LibraryInUse : util::ErrorEnum::DatabaseFailed;
            MsgResultThingsLibInfo fail{};
            fail.failedThingsLibId = id;
            fail.resCode           = static_cast<uint32_t>(error);
            fail.resMsg =
                inUse ? "api.error." + util::ErrorEnumName(error) : std::error_condition(error).message();
            ret.resData.failedThingsLibList.push_back(std::move(fail));
        }
    }
    return ret;
}

ThingsLib::MsgQueryThingsLibInfoSend MessageThingsLibHandler::Handle(
    ThingsLib::MsgQueryThingsLibInfoRecv&& data, std::error_condition& errc) {
    if (data.pageNum < 1 || data.pageSize < 1) {
        throw util::ErrorMessage(util::ErrorEnum::ParameterException, "Pagination cannot be less than 1");
    }
    ThingsLib::MsgQueryThingsLibInfoSend ret{};
    db::ThingsLibQueryCondition cond{};
    cond.camera_id             = data.cameraId;
    cond.task_type             = data.taskType;
    cond.things_lib_type       = data.thingsLibType;
    cond.things_lib_name       = data.thingsLibName;
    cond.things_lib_id         = data.thingsLibId;
    cond.page_num              = data.pageNum;
    cond.page_size             = data.pageSize;
    auto dbResult              = dao_svc_.QueryThingsLib(cond);
    ret.resData.searchAll      = dbResult.search_all;
    ret.resData.thingsLibCount = dbResult.things_lib_count;
    for (auto& r : dbResult.things_lib_list) {
        MsgQueryThingsLibInfoS::ThingsFeatureLib lib{};
        lib.id                = r.id;
        lib.name              = r.name;
        lib.type              = r.type;
        lib.threshold         = r.threshold;
        lib.maxThingsNumber   = r.max_things_number;
        lib.strangerAlarm     = r.stranger_alarm;
        lib.strangerThreshold = r.stranger_threshold;
        lib.thingsNumber      = r.things_number;
        lib.createTimestamp   = r.create_timestamp;
        lib.updateTimestamp   = r.update_timestamp;
        ret.resData.thingsLibList.push_back(std::move(lib));
    }
    if (ret.resData.thingsLibCount <= 0 && !data.thingsLibId.empty()) {
        errc = util::ErrorEnum::NoSuchId;
    }
    return ret;
}

ThingsLib::MsgQueryThingsPicturesSend MessageThingsLibHandler::Handle(
    ThingsLib::MsgQueryThingsPicturesRecv&& data, std::error_condition& /*errc*/) {
    if (data.pageNum < 1 || data.pageSize < 1) {
        throw util::ErrorMessage(util::ErrorEnum::ParameterException, "Pagination cannot be less than 1");
    }
    ThingsLib::MsgQueryThingsPicturesSend ret{};
    db::ThingsQueryCondition cond{};
    cond.things_lib_id_list = data.thingsLibIdList;
    cond.things_lib_type    = data.thingsLibType;
    cond.things_id          = data.thingsId;
    cond.picture_name       = data.pictureName;
    cond.page_num           = data.pageNum;
    cond.page_size          = data.pageSize;
    cond.query_id           = data.queryId;
    auto dbResult           = dao_svc_.QueryThings(cond);
    ret.resData.queryId     = dbResult.query_id;
    ret.resData.totalCount  = dbResult.total_count;
    for (auto& r : dbResult.things_list) {
        MsgQueryThingsPicturesS::ArticlesReid item{};
        item.id              = r.id;
        item.pictureName     = r.picture_name;
        item.pictureUrl      = r.picture_url.empty() ? r.id + ".jpg" : r.picture_url;
        item.createTimestamp = r.create_timestamp;
        item.updateTimestamp = r.update_timestamp;
        item.feature         = std::move(r.feature);
        item.thingsLib.id    = r.things_lib.id;
        item.thingsLib.name  = r.things_lib.name;
        item.pictureUrl      = BuildThingsPictureUrl(item.pictureUrl);
        ret.resData.thingsList.push_back(std::move(item));
    }
    return ret;
}

ThingsLib::MsgGetThingsPictureSend MessageThingsLibHandler::Handle(ThingsLib::MsgGetThingsPictureRecv&& data,
                                                                   std::error_condition& errc) {
    ThingsLib::MsgGetThingsPictureSend ret{};
    if (data.rect &&
        (data.rect->w <= 0.0 || data.rect->h <= 0.0 || data.rect->x >= 1.0 || data.rect->y >= 1.0)) {
        errc = util::ErrorEnum::InvalidParam;
        return ret;
    }
    auto picture = camera_task_config_.CaptureImage(data.cameraId);
    if (!picture) {
        errc = util::ErrorEnum::ImageCatchFailed;
        return ret;
    }
    if (data.rect) {
        const auto& rect  = *data.rect;
        const auto width  = picture->GetWidth();
        const auto height = picture->GetHeight();
        const auto left   = static_cast<int>(std::lround(rect.x * width));
        const auto top    = static_cast<int>(std::lround(rect.y * height));
        const auto right  = static_cast<int>(std::lround(std::min(1.0, rect.x + rect.w) * width));
        const auto bottom = static_cast<int>(std::lround(std::min(1.0, rect.y + rect.h) * height));
        if (right <= left || bottom <= top) {
            errc = util::ErrorEnum::InvalidParam;
            return ret;
        }
        auto& transform = service::ServiceRegistry::Instance().Get<service::IVideoFrameTransform>();
        picture         = transform.Crop(picture, {left, top, right - left, bottom - top});
        if (!picture) {
            errc = util::ErrorEnum::ImageCatchFailed;
            return ret;
        }
    }
    auto jpeg = video_codec_.EncodeJpeg(picture);
    if (jpeg.empty()) {
        errc = util::ErrorEnum::DecodeFailed;
        return ret;
    }
    std::string jpgName = util::GenerateUUID() + ".jpg";
    std::string jpgPath =
        (std::filesystem::path(cosmo::path::GetArticlesReidLibPhotoDir()) / jpgName).string();
    if (!util::WriteFile(jpgPath, reinterpret_cast<const uint8_t*>(jpeg.data()),
                         static_cast<int>(jpeg.size()))) {
        errc = util::ErrorEnum::Failed;
        return ret;
    }
    ret.resData.pictureUrl = cosmo::path::GetWebDir(jpgPath);
    return ret;
}

ThingsLib::MsgAddLibThingsSend MessageThingsLibHandler::Handle(ThingsLib::MsgAddLibThingsRecv&& data,
                                                               std::error_condition& /*errc*/) {
    ThingsLib::MsgAddLibThingsSend ret{};
    if (static_cast<Operation>(data.thingsOperation) != Operation::Add) {
        throw util::ErrorMessage(util::ErrorEnum::OperationNotSupport);
    }
    if (data.thingsList.empty()) {
        throw util::ErrorMessage(util::ErrorEnum::ParameterException, "Object list cannot be empty");
    }

    auto libraryLock = camera_task_config_.LockLibraryUpdate();
    for (auto& thing : data.thingsList) {
        std::string thingId = util::GenerateUUID();
        std::vector<uint8_t> picBin;
        if (!thing.pictureData.empty()) {
            picBin = std::move(thing.pictureData);
        } else if (!thing.pictureBase64.empty()) {
            picBin = util::DecBase64Vec(thing.pictureBase64);
        } else if (!thing.pictureUrl.empty()) {
            // pictureUrl is joined under the base dir and must stay confined to it to block
            // path traversal (CWE-22).
            const auto base_dir = cosmo::path::GetBaseDir();
            auto picture_path   = std::filesystem::path(thing.pictureUrl.ToString());
            if (picture_path.parent_path() ==
                cosmo::path::GetWebDir(cosmo::path::GetArticlesReidLibPhotoDir())) {
                picture_path = picture_path.relative_path();
            }
            const auto src_path = (std::filesystem::path(base_dir) / picture_path).string();
            if (!cosmo::path::IsWithinRoot(base_dir, src_path) || !util::FileExist(src_path)) {
                LOG_WARN(
                    "AddLibThings skip: path outside base dir or not found, pictureUrl:{} "
                    "resolved:{}",
                    thing.pictureUrl, src_path);
                continue;
            }
            std::ifstream ifs(src_path, std::ios::binary);
            picBin.assign(std::istreambuf_iterator<char>(ifs), std::istreambuf_iterator<char>());
        }
        auto frame = video_codec_.DecodeJpeg(picBin);
        if (!frame) {
            LOG_WARN("AddLibThings skip: JPEG decode failed for thing: {}", thing.pictureName);
            continue;
        }
        auto jpeg = video_codec_.EncodeJpeg(frame);
        if (jpeg.empty()) {
            LOG_WARN("AddLibThings skip: JPEG encode failed for thing: {}", thing.pictureName);
            continue;
        }
        std::string jpgPath =
            (std::filesystem::path(cosmo::path::GetArticlesReidLibPhotoDir()) / (thingId + ".jpg")).string();
        if (!util::WriteFile(jpgPath, reinterpret_cast<const uint8_t*>(jpeg.data()),
                             static_cast<int>(jpeg.size()))) {
            LOG_WARN("AddLibThings skip: write file failed: {}", jpgPath);
            continue;
        }
        // Enter database with empty features first, complete object feature extraction pipeline later
        if (!dao_svc_.AddArticlesReid(thingId, data.thingsLibId.ToString(), thing.pictureName, {})) {
            // The library may have been deleted before this request acquired its lock.
            std::error_code cleanupError;
            std::filesystem::remove(jpgPath, cleanupError);
            LOG_WARN("AddLibThings skip: database insert failed for thingId: {}, cleanup: {}", thingId,
                     cleanupError.message());
            continue;
        }
        ret.resData.thingsId.push_back(thingId);
    }
    return ret;
}

ThingsLib::MsgAddLibThingsSend MessageThingsLibHandler::Handle(ThingsLib::MsgAddLibThingsRecv&& data,
                                                               const RequestDispatchContext& context,
                                                               std::error_condition& errc) {
    std::vector<std::string> upload_ids;
    std::vector<std::size_t> upload_indices;
    for (std::size_t index = 0; index < data.thingsList.size(); ++index) {
        const auto& thing = data.thingsList[index];
        if (thing.pictureUploadId.empty()) {
            continue;
        }
        if (!thing.pictureBase64.empty() || !thing.pictureUrl.empty()) {
            errc = util::ErrorEnum::InvalidParam;
            return {};
        }
        upload_ids.push_back(thing.pictureUploadId);
        upload_indices.push_back(index);
    }
    if (upload_ids.empty()) {
        return Handle(std::move(data), errc);
    }

    std::vector<std::vector<std::uint8_t>> images;
    errc = detail::ConsumeStagedImages(context, upload_ids, images);
    if (errc != util::ErrorEnum::Success) {
        return {};
    }
    for (std::size_t index = 0; index < images.size(); ++index) {
        data.thingsList[upload_indices[index]].pictureData = std::move(images[index]);
    }
    return Handle(std::move(data), errc);
}

ThingsLib::MsgBindTaskThingsLibSend MessageThingsLibHandler::Handle(
    ThingsLib::MsgBindTaskThingsLibRecv&& data, std::error_condition& errc) {
    ThingsLib::MsgBindTaskThingsLibSend ret{};
    auto libraryLock = camera_task_config_.LockLibraryUpdate();
    std::vector<std::string> bindLibs;

    if (data.searchAll || data.thingsLibId.empty()) {
        bindLibs = dao_svc_.GetAllArticlesReidLibs();
    } else {
        auto allLibs = dao_svc_.GetAllArticlesReidLibs();
        for (auto& id : data.thingsLibId) {
            auto sid = id.ToString();
            auto it  = std::find(allLibs.begin(), allLibs.end(), sid);
            if (it != allLibs.end()) {
                bindLibs.push_back(sid);
            } else {
                MsgResultThingsLibInfo info{};
                info.failedThingsLibId = sid;
                info.resCode           = static_cast<uint32_t>(util::ErrorEnum::NoSuchId);
                info.resMsg            = "Bound object library does not exist";
                ret.resData.failedThingsLibList.push_back(std::move(info));
            }
        }
    }

    errc = camera_task_config_.BindTaskLibPara(data.cameraId, data.algorithmCode, bindLibs,
                                               std::string(key::target::PARAM_COMMODITY_SET));
    return ret;
}

ThingsLib::MsgDeleteLibThingsSend MessageThingsLibHandler::Handle(ThingsLib::MsgDeleteLibThingsRecv&& data,
                                                                  std::error_condition& errc) {
    ThingsLib::MsgDeleteLibThingsSend ret{};
    auto libraryLock = camera_task_config_.LockLibraryDeletion();
    if (data.removeAll) {
        if (!data.thingsLibId.empty()) {
            if (!dao_svc_.ClearArticlesReidLib(data.thingsLibId)) {
                errc = util::ErrorEnum::DatabaseFailed;
            }
        } else {
            for (const auto& id : dao_svc_.GetAllArticlesReidLibs()) {
                if (!dao_svc_.ClearArticlesReidLib(id)) {
                    errc = util::ErrorEnum::DatabaseFailed;
                }
            }
        }
        return ret;
    }
    for (auto& thingsId : data.thingsIdList) {
        if (!dao_svc_.RemoveArticlesReid(thingsId, data.thingsLibId)) {
            MsgResultInfo fail{};
            fail.id      = thingsId;
            fail.resCode = static_cast<uint32_t>(util::ErrorEnum::DatabaseFailed);
            fail.resMsg  = std::error_condition(util::ErrorEnum::DatabaseFailed).message();
            ret.failedList.push_back(std::move(fail));
        }
    }
    return ret;
}
}  // namespace cosmo
