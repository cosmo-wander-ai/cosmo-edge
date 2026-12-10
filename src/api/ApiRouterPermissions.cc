#include <limits>

#include "api/ApiRouterInternal.h"
#include "service/detail/ServiceRegistry.h"
#include "service/network/IAuthService.h"
#include "util/PaginationHelper.h"

namespace cosmo {
namespace {
    using service::AccountPermissions;
    constexpr auto live = "/bigScreen/warnningScreen";

    std::vector<std::string> Categories(const AccountPermissions& access) {
        std::vector<std::string> result;
        if (access.HasPage("/eventQuery/alarmRecord"))
            result = {"2", "3"};
        if (access.HasPage("/eventQuery/faceBody"))
            result.emplace_back("1");
        if (access.HasPage("/eventQuery/carStatistics"))
            result.emplace_back("10");
        return result;
    }

    bool PageAllows(const AccountPermissions& access, const std::string& route) {
        static const std::map<std::string, std::vector<std::string>> routes{
            {"/home", {"system/queryhardwareresource"}},
            {live, {"system/querypopupparam", "algorithm/page"}},
            {"/eventQuery/alarmRecord", {"algorithm/page"}},
            {"/eventQuery/faceBody", {"algorithm/page", "library/queryfacelibinfo"}},
            {"/eventQuery/carStatistics", {"system/dict"}},
            {"/eventQuery/trafficStatistics", {"algorithm/passflowlist"}},
            {"/videoAccess", {"camera/queryusbcameralist", "camera/onvifinterfaces"}},
            {"/imageAnalysis",
             {"algorithm/page", "algorithm/layout/detail", "aihost/ptaskcreate", "aihost/ptaskcancle",
              "aihost/ptaskdetectpic", "atomic/model/uploadcapabilities", "atomic/model/uploadtemp",
              "atomic/model/cancelupload"}},
            {"/gam/countManagement",
             {"algorithm/page", "algorithm/layout/list", "algorithm/layout/detail", "atomic/action/list",
              "algorithm/layout/save"}},
            {"/gam/atomicModel",
             {"atomic/model/page", "atomic/model/list", "atomic/model/getconfig",
              "atomic/model/getmodelcomponents", "atomic/model/update", "atomic/model/saveconfig",
              "atomic/model/uploadcapabilities", "atomic/model/uploadtemp", "atomic/model/cancelupload",
              "atomic/model/add", "atomic/model/importmodel", "algorithm/page", "system/querydeviceinfo"}},
            {"/basePicManagement/people",
             {"library/queryfacelibinfo", "library/queryfaces", "library/modifyfacelib",
              "library/deletefacelib", "library/deleteperson", "library/modifyperson"}},
            {"/basePicManagement/workClothes",
             {"bodylibrary/querypersonlibinfo", "bodylibrary/querypersonpictures",
              "bodylibrary/modifypersonlib", "bodylibrary/deletepersonlib", "bodylibrary/deletelibperson"}},
            {"/audioManagement/audio",
             {"audio/queryaudiofile", "audio/deleteaudiofile", "audio/querylocalaudioout",
              "audio/setlocalaudioout"}},
            {"/peripheralManagement/sound",
             {"audio/queryaudiodevice", "audio/deleteaudiodevice", "audio/modifyaudiodevice",
              "audio/testaudiodevice", "audio/queryaudiofile", "network/querynetcard"}},
            {"/strategyManagement/linkageStrategy",
             {"alarmstrage/storages", "alarmstrage/page", "alarmstrage/add", "alarmstrage/update",
              "alarmstrage/switch", "alarmstrage/delete"}},
            {"/dataDocking/index",
             {"system/querydocumenturl", "system/queryhttpinterfaceparam", "system/queryiotnetworkparam",
              "system/querymqttadapterparam", "system/sethttpinterfaceparam", "system/setmqttadapterparam",
              "system/modifyiotnetworkparam"}},
            {"/systemManagement/systemConfig",
             {"system/querydevrestartparam", "system/modifydevrestartparam", "system/querytime",
              "system/modifytime", "system/ntpdate"}},
            {"/systemManagement/netConfig",
             {"network/querynetworkstatus", "network/querynetcard", "network/querynetdns",
              "network/modifynetcard", "network/modifynetdns", "network/networkqualitycheck",
              "network/ipaccessiblecheck"}},
            {"/systemManagement/systemMaintain",
             {"system/querydevicestatus", "system/querymodelauthorization"}},
            {"/systemManagement/customConfig", {"system/setsystemlogo"}}};
        for (const auto& page : access.pages) {
            auto it = routes.find(page);
            if (it != routes.end() &&
                std::find(it->second.begin(), it->second.end(), route) != it->second.end())
                return true;
        }
        return false;
    }
}  // namespace

// Return false only for a route explicitly permitted to use the original handler.
bool ApiRouter::DispatchRestricted(const RequestDispatchContext& ctx, const std::string& body,
                                   std::string& response) {
    const std::string prefix = "/gtw/cwai/";
    auto uri                 = util::ToLower(ctx.uri);
    auto route               = uri.compare(0, prefix.size(), prefix) == 0 ? uri.substr(prefix.size()) : uri;
    auto access =
        service::ServiceRegistry::Instance().Get<service::IAuthService>().Permissions(ctx.principal);
    std::error_condition err = util::ErrorEnum::Success;
    if (route == "users/me" || route == "login/modifypassword" || route == "system/querysystemlogo" ||
        PageAllows(access, route))
        return false;
    const auto categories = Categories(access);
    bool cameraPage = access.HasPage(live) || access.HasPage("/home") || access.HasPage("/videoAccess") ||
                      !categories.empty() || access.HasPage("/eventQuery/trafficStatistics");
    if (cameraPage && route == "camera/page") {
        response = detail::DispatchJsonImpl<camera::MsgPageRecv>(
            GetMessageFrom(), body, err, [&](auto&& request, auto& error) {
                int page = request.pageNum, size = request.pageSize;
                request.pageNum  = 1;
                request.pageSize = std::numeric_limits<int>::max();
                auto result      = camera_handler_->Handle(std::move(request), error);
                auto& rows       = result.resData.rows;
                rows             = util::PaginationHelper::Paginate(
                    rows.begin(), rows.end(), page, size, result.resData.total,
                    [&](const auto& row) { return access.HasChannel(row.videoChannelId); },
                    [](auto row) {
                        row.url.clear();
                        return row;
                    });
                return result;
            });
        return true;
    }
    if (route == "event/page" || (route == "event/exportalarm" && !categories.empty())) {
        auto scoped = [&](auto&& request, auto& error) {
            using Result = decltype(event_handler_->Handle(std::move(request), error));
            if (access.channels.empty() || categories.empty())
                return Result{};
            if (request.categorys.empty())
                request.categorys = categories;
            else {
                auto& values = request.categorys;
                values.erase(std::remove_if(values.begin(), values.end(),
                                            [&](const auto& value) {
                                                return std::find(categories.begin(), categories.end(),
                                                                 value) == categories.end();
                                            }),
                             values.end());
                if (values.empty())
                    return Result{};
            }
            request.allowedChannels = access.channels;
            return event_handler_->Handle(std::move(request), error);
        };
        if (route == "event/page")
            response = detail::DispatchJsonImpl<Event::MsgPageRecv>(GetMessageFrom(), body, err, scoped);
        else
            response =
                detail::DispatchJsonImpl<Event::MsgExportAlarmRecv>(GetMessageFrom(), body, err, scoped);
        return true;
    }
    auto data = nlohmann::json::parse(body, nullptr, false);
    if (data.is_object()) {
        auto channel = data.find("channelId");
        if (channel != data.end() && channel->is_string() && access.HasChannel(channel->get<std::string>())) {
            if (access.HasPage(live) &&
                (route == "livestream/requestlivestream" || route == "livestream/streamkeepalive" ||
                 route == "livestream/streamstop"))
                return false;
            if (access.HasPage("/eventQuery/trafficStatistics") && route == "event/querypassengerflownumber")
                return false;
        }
    }
    err      = util::ErrorEnum::OperationNotSupport;
    response = detail::ErroResult("当前账号无此操作权限", err);
    return true;
}
}  // namespace cosmo
