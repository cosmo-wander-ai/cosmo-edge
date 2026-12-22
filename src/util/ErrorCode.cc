// ErrorCode — Segmented error codes. E.g. generic error codes are 0x0-0x10000. Other types ...

#include "util/ErrorCode.h"

namespace cosmo::util {

template <typename T = void>
std::string Translate(const std::string& str) {
    return str;
}

template <>
inline std::string Translate<void>(const std::string& str) {
    return str;
}

struct ErrorCategory : public std::error_category {
    const char* name() const noexcept override;
    std::string message(int) const override;
};

namespace {
    const ErrorCategory& GetErrorCategory() {
        static ErrorCategory cate{};
        return cate;
    }
}  // namespace

std::error_condition make_error_condition(cosmo::util::ErrorEnum code) {
    return {static_cast<int>(code), GetErrorCategory()};
}

const char* ErrorCategory::name() const noexcept {
    return "CWAI Error";
}

#define CaseStr(X, Y)                                                                                        \
    case cosmo::util::ErrorEnum::X:                                                                          \
        return Translate<cosmo::util::ErrorEnum>(Y)

#define Case(X) CaseStr(X, #X)

std::string ErrorCategory::message(int code) const {
    switch (static_cast<cosmo::util::ErrorEnum>(code)) {
        CaseStr(Success, "成功");
        CaseStr(NotImplement, "接口未实现");
        CaseStr(Created, "目标已经被创建");
        CaseStr(NotCreated, "目标未创建");
        CaseStr(NotInit, "目标未初始化");
        CaseStr(Failed, "失败");
        CaseStr(TimeSyncFailed, "时间同步失败");
        CaseStr(TaskCreateFailed, "任务创建失败");
        CaseStr(ResourceLimit, "资源不足");
        CaseStr(CreateToManyTimes, "任务重建失败");
        CaseStr(SysErr, "系统错误");
        CaseStr(NoMem, "没有足够的内存");
        CaseStr(InValidMem, "无效的内存");
        CaseStr(InvalidParam, "无效的参数");
        CaseStr(MandatoryParamMiss, "必要参数缺失");
        CaseStr(FileOpenFailed, "文件打开失败");
        CaseStr(FileNotOpened, "文件未打开就读取");
        CaseStr(FileNotExist, "文件不存在");
        CaseStr(FileNotSupport, "文件不支持");
        CaseStr(FileSizeSmall, "文件尺寸太小");
        CaseStr(FileSizeBig, "文件尺寸太大");
        CaseStr(FileDecryptFailed, "文件解密失败");
        CaseStr(FileAnalysisFailed, "文件解析失败");
        CaseStr(LicenseDeviceNotMatch, "授权文件不匹配");
        CaseStr(ParameterException, "参数异常");
        CaseStr(ParameterLenError, "参数长度不合法");
        CaseStr(AlgProcessException, "流程不支持");
        CaseStr(InvalidImage, "输入图像不合法或者空");
        CaseStr(FlowDataNull, "动作流数据为空");
        CaseStr(FlowDataInvalid, "动作流数据异常");
        CaseStr(FrameDataInvalid, "帧数据异常");
        CaseStr(FlowDataInputInvalid, "动作流输入数据异常");
        CaseStr(ServiceNotInit, "服务未启动");
        CaseStr(DependServiceNotInit, "依赖的服务未启动");
        CaseStr(DependLibEmpty, "依赖的库为空");
        CaseStr(FaceLibraryNotConfigured, "没有设置人脸底库，请先选择人脸分组");
        CaseStr(PicturePairInputRequired, "双图比对需要分别提供图片 A 和图片 B");
        CaseStr(PicturePairUnexpectedReference, "该场景仅支持单张图片，请选择双图比对场景");
        CaseStr(PicturePairNoTarget, "图片中没有符合条件的目标，请检查图片内容、尺寸和质量阈值");
        CaseStr(PicturePairMultipleTargets, "图片中有多个符合条件的目标，请使用仅包含一个目标的图片");
        CaseStr(PicturePairInvalidFeature, "图片特征无效或维度不一致，无法比对");
        CaseStr(PicturePairInvalidCalibration, "特征模型的比对分数配置无效，无法比对");
        CaseStr(BodyLibraryNotConfigured, "没有设置工服底库，请先选择工服分组");
        CaseStr(PersonLibNotEmpty, "工服库删除失败，工服库绑定了工服照");
        CaseStr(NotSupport, "系统支持问题");
        CaseStr(FileMoveFailed, "文件移动失败");
        CaseStr(UpgradeFileVerifyFailed, "安装包校验错误");
        CaseStr(UpgradeFileChipType, "安装包芯片类型错误");
        CaseStr(UpgradeFileNotMatch, "安装包信息不匹配");
        CaseStr(UpgradeFileVersion, "安装包版本不匹配");
        CaseStr(UpgradeHaveTasks, "有升级任务");
        CaseStr(UpLoadDataEmpty, "上传的数据为空");
        CaseStr(FileTypeParamEmpty, "上传的文件类型为空");
        CaseStr(IpProbeFailed, "IP 探测错误");
        CaseStr(MaxCountLimit, "最大数量限制");
        CaseStr(NoSuchId, "未找到ID");
        CaseStr(ExistedId, "ID重复");
        CaseStr(ExistedName, "名称重复");
        CaseStr(FaceLibNotEmpty, "脸库不为空，不能删除");
        CaseStr(FaceLibCountOverFlow, "脸库数量达到上限");
        CaseStr(DebugQuit, "测试退出");
        CaseStr(InterfaceNotSupport, "接口不支持");
        CaseStr(PersonLibOverflow, "工服库单库工服照达到上限");
        CaseStr(ArticlesReidLibNotEmpty, "物品库删除失败，物品库绑定了物品照");
        CaseStr(PersonInAllLibOverflow, "各工服库工服照总数达到上限");
        CaseStr(PersonPicTargetOverflow, "单张照片工服数超过1");
        CaseStr(PersonNotDetected, "照片未检测到人体工服");
        CaseStr(PersonPicSizeIllegal, "工服照片像素不合格");
        CaseStr(PersonPicQualityIllegal, "工服照片质量不合格");
        CaseStr(DecodeFailed, "图像解码失败");
        CaseStr(EncodeFailed, "编码路数超过上线");
        CaseStr(AlarmOutputUnavailable, "告警输出不可用，请检查板卡映射和 GPIO 初始化");
        CaseStr(UnknownOperation, "操作类型错误");
        CaseStr(LibraryInUse, "该库已被任务引用，请先解除绑定后再删除");

        CaseStr(AuthFailed, "鉴权失败");
        CaseStr(LoginFailed, "登录失败");
        CaseStr(NotLogin, "未登录");
        CaseStr(OldPasswdWrong, "旧密码错误");
        CaseStr(LoginFrequence, "登录太频繁");
        CaseStr(UnZipFileFailed, "解压文件失败");
        CaseStr(ModelFileName, "模型文件名不对");
        CaseStr(ModelFileLack, "模型文件缺失");
        CaseStr(ModelFileAnalysis, "模型文件解析出错");
        CaseStr(ModelFileNotMatch, "模型文件不匹配");
        CaseStr(ModelFilePlatform, "模型文件不适配该平台");
        CaseStr(IDNotExist, "配置不存在");
        CaseStr(IDExist, "配置已存在，不允许重复添加");
        CaseStr(TimeTemplateNotExist, "时间模板不存在，不允许设置");
        CaseStr(TimeTemplateInUse, "时间模板使用中，不允许删除");
        CaseStr(TimeTemplateCountLimit, "时间模板数量超过上限");
        CaseStr(DefaultCantBeDelete, "默认不可删除");
        CaseStr(DefaultCantBeUpdate, "默认不可修改");
        CaseStr(DefaultCantBeExport, "默认不可导出");
        CaseStr(CameraNotExist, "相机不存在");
        CaseStr(CameraNotOnline, "相机不在线");
        CaseStr(CameraCountLimit, "相机数量达到上限");
        CaseStr(TaskNotExist, "任务不存在");
        CaseStr(AlgorithmNotExist, "算法不存在");
        CaseStr(AlgorithmInUse, "算法正在被使用，删除失败，请先在任务中删除该算法");
        CaseStr(TaskTooMuch, "通道下的任务数太多");
        CaseStr(TooMuchAreas, "区域太多");
        CaseStr(LackArea, "缺少区域");
        CaseStr(DatabaseFailed, "数据库操作失败");
        CaseStr(MvDebugModel, "调试模式.......无法响应正常消息");

        CaseStr(ActionReady, "动作已初始化未启动");
        CaseStr(ActionStart, "动作已启动");
        CaseStr(ActionStop, "动作已停止");

        CaseStr(VideoResolutionNotSupport, "视频分辨率不支持");
        CaseStr(VideoFormatNotSupport, "视频格式不支持");

        CaseStr(DemuxOpenInvalidUrl, "流地址无效");
        CaseStr(DemuxOpenStreamFail, "取流打开流失败");
        CaseStr(DemuxOpenStreamUnauthorized, "取流校验失败");
        CaseStr(DemuxFindStreamFail, "取流查找流失败");
        CaseStr(DemuxFindVideoStreamFail, "取流查找流失败");
        CaseStr(DemuxInitBsfcFail, "取流查找流失败");
        CaseStr(DemuxGetStreamFail, "取流查找流失败");
        CaseStr(DemuxStreamStart, "开始取流");
        CaseStr(DemuxStreamClosed, "取流结束");
        CaseStr(DemuxReadStreamFail, "读流失败");
        CaseStr(DemuxNoData, "取流无数据");
        CaseStr(DecoderColorConvertFailed, "图像色彩转换失败");
        CaseStr(DecoderResizePaddingFailed, "图像Padding失败");
        CaseStr(DecoderFrameFailed, "解码帧数据失败");
        CaseStr(LiveStreamPublishFailed, "实时预览推流失败");
        CaseStr(LiveStreamReadyTimeout, "实时预览首帧超时");
        CaseStr(LiveStreamStopped, "实时预览已停止");

        CaseStr(ImageDecodeFailed, "图像解码失败");
        CaseStr(ImageDownloadFailed, "图像下载失败");
        CaseStr(ImageResolutionInvalid, "图像分辨率不合法");
        CaseStr(ImageContentSizeInvalid, "图像内容大小不合法");
        CaseStr(ImageContentDecryptionFailed, "图像内容解密失败");
        CaseStr(ImageChannelCountInvalid, "图像通道数量不合法");
        CaseStr(ImageReadFailed, "照片读取失败");
        CaseStr(ImageCatchFailed, "通道照片抓取失败");
        CaseStr(ImageEncodeFailed, "图片编码失败");

        CaseStr(FaceIsNotInTheMiddle, "人脸需要在照片的中间");
        CaseStr(FaceIsTooSmall, "人脸像素小于120*120，请重新上传");
        CaseStr(FaceIsIncomplete, "人脸位置越过图像边界");
        CaseStr(QualityNotEnough, "质量不足80分，请重新上传");
        CaseStr(GetFeatureFailed, "特征值提取失败");
        CaseStr(InternalError, "内部错误，请重试");
        CaseStr(NoFaceDetected, "未检测到人脸，请重新上传");

        CaseStr(ArticlesReidLibCountOverFlow, "物品库数量达到上限");
        CaseStr(ArticlesReidPicSizeIllegal, "物品照片像素不合格");
        CaseStr(ArticlesReidLibOverflow, "物品库单库物品照达到上限");
        CaseStr(ArticlesReidInAllLibOverflow, "各物品库物品照总数达到上限");
        CaseStr(ArticlesReidElementNotEmpty, "物品元素不能为空");

        CaseStr(StrategyNotExist, "外设编排策略不存在");

        CaseStr(NoAuthService, "服务未授权");
        CaseStr(AuthExpiredService, "服务授权过期");
        CaseStr(AuthServiceCountLimit, "授权数量不够");
        CaseStr(AuthServiceFileAnalysisFailed, "授权文件解析失败");

        CaseStr(AI_FAILED, "AI错误");
        CaseStr(AI_INST_CREATED, "AI实例已创建");
        CaseStr(AI_INST_CREATEFAILED, "AI实例创建失败");
        CaseStr(AI_INST_NOTCREATED, "AI实例未创建");
        CaseStr(AI_INIT_PARAMERR, "AI初始化参数错误");
        CaseStr(AI_DETECT_FAILED, "AI检测错误");
        CaseStr(AI_CLASSIFY_FAILED, "AI分类错误");
        CaseStr(AI_LANDMARK_FAILED, "AI关键点错误");
        CaseStr(AI_FEATURE_FAILED, "AI特征提取错误");
        CaseStr(AI_TRACK_FAILED, "AI追踪错误");
        CaseStr(AI_TRACK_PARAM_INVALID, "AI追踪错误");
        CaseStr(AI_FORWARD_FAILED, "AI推理错误");
        CaseStr(AI_PARSE_OUTPUT_FAILED, "AI结果解析错误");
        CaseStr(AI_FACE_OUTPUT_OVERFLOW, "人脸检测输出超出容量，本帧未产生检测结果");
        CaseStr(AI_PERSON_OUTPUT_OVERFLOW, "行人检测输出超出容量，本帧未产生检测结果");
        CaseStr(AI_HS_OUTPUT_OVERFLOW, "头肩检测输出超出容量，本帧未产生检测结果");
        CaseStr(AI_MOUSE_OUTPUT_OVERFLOW, "鼠患检测输出超出容量，本帧未产生检测结果");
        CaseStr(AI_RUBBISH_OUTPUT_OVERFLOW, "垃圾堆检测输出超出容量，本帧未产生检测结果");
        CaseStr(AI_FIRE_OUTPUT_OVERFLOW, "火焰烟雾检测输出超出容量，本帧未产生检测结果");
        CaseStr(AI_VEHICLE_OUTPUT_OVERFLOW, "车辆检测输出超出容量，本帧未产生检测结果");

        CaseStr(OperationNotSupport, "操作不支持");
        CaseStr(ExistedPersonSerialNumber, "人员编号重复");
        CaseStr(PolygonIntersection, "多边形相交");
        CaseStr(VcpCheckFailed, "云升级版本检查失败");
        CaseStr(AuthApiCallFailed, "授权平台接口调用失败");
        CaseStr(AuthSignVerifyFailed, "签名验证失败");
        CaseStr(AuthQueryFailed, "算法授权失败");
        CaseStr(AuthServiceFailed, "服务授权失败");
        CaseStr(AuthPlatFailed, "授权失败（授权码错误或余额不足等）");
        CaseStr(AuthEmpty, "授权服务为空");

        CaseStr(ActionAlgNotExist, "编排算法不存在");
        CaseStr(ActionAlgDownLoadFailed, "编排算法下载失败");
        CaseStr(ActionAlgGetAtomicCodeList, "编排算法获取原子算法列表失败");
        CaseStr(ActionAlgCreateFailed, "编排算法创建失败");
        CaseStr(ActionAlgLoadFailed, "编排算法加载失败");
        CaseStr(ActionFailed, "算法编排失败");
        CaseStr(ActionAlgArrangeConfigFail, "算法配置读取失败");
        default:
            break;
    }
    return {};
}

#define CaseName(X)                                                                                          \
    case cosmo::util::ErrorEnum::X:                                                                          \
        return #X

std::string ErrorEnumName(ErrorEnum code) {
    switch (code) {
        CaseName(Success);
        CaseName(NotImplement);
        CaseName(Created);
        CaseName(NotCreated);
        CaseName(NotInit);
        CaseName(Failed);
        CaseName(TimeSyncFailed);
        CaseName(TaskCreateFailed);
        CaseName(ResourceLimit);
        CaseName(CreateToManyTimes);
        CaseName(SysErr);
        CaseName(NoMem);
        CaseName(InValidMem);
        CaseName(InvalidParam);
        CaseName(MandatoryParamMiss);
        CaseName(FileOpenFailed);
        CaseName(FileNotOpened);
        CaseName(FileNotExist);
        CaseName(FileNotSupport);
        CaseName(FileSizeSmall);
        CaseName(FileSizeBig);
        CaseName(FileAnalysisFailed);
        CaseName(FileDecryptFailed);
        CaseName(LicenseDeviceNotMatch);
        CaseName(ParameterException);
        CaseName(ParameterLenError);
        CaseName(AlgProcessException);
        CaseName(InvalidImage);
        CaseName(FlowDataNull);
        CaseName(FlowDataInvalid);
        CaseName(FrameDataInvalid);
        CaseName(FlowDataInputInvalid);
        CaseName(ServiceNotInit);
        CaseName(DependServiceNotInit);
        CaseName(DependLibEmpty);
        CaseName(FaceLibraryNotConfigured);
        CaseName(PicturePairInputRequired);
        CaseName(PicturePairUnexpectedReference);
        CaseName(PicturePairNoTarget);
        CaseName(PicturePairMultipleTargets);
        CaseName(PicturePairInvalidFeature);
        CaseName(PicturePairInvalidCalibration);
        CaseName(BodyLibraryNotConfigured);
        CaseName(PersonLibNotEmpty);
        CaseName(NotSupport);
        CaseName(FileMoveFailed);
        CaseName(UpgradeFileVerifyFailed);
        CaseName(UpgradeFileChipType);
        CaseName(UpgradeFileNotMatch);
        CaseName(UpgradeFileVersion);
        CaseName(UpgradeHaveTasks);
        CaseName(UpLoadDataEmpty);
        CaseName(FileTypeParamEmpty);
        CaseName(IpProbeFailed);
        CaseName(MaxCountLimit);
        CaseName(NoSuchId);
        CaseName(ExistedId);
        CaseName(ExistedName);
        CaseName(FaceLibNotEmpty);
        CaseName(FaceLibCountOverFlow);
        CaseName(DebugQuit);
        CaseName(InterfaceNotSupport);
        CaseName(ArticlesReidLibNotEmpty);
        CaseName(PersonLibOverflow);
        CaseName(PersonInAllLibOverflow);
        CaseName(PersonPicTargetOverflow);
        CaseName(PersonElementNotEmpty);
        CaseName(PersonNotDetected);
        CaseName(PersonPicQualityIllegal);
        CaseName(PersonPicSizeIllegal);
        CaseName(DecodeFailed);
        CaseName(EncodeFailed);
        CaseName(AlarmOutputUnavailable);
        CaseName(UnknownOperation);
        CaseName(LibraryInUse);
        CaseName(AuthFailed);
        CaseName(LoginFailed);
        CaseName(NotLogin);
        CaseName(OldPasswdWrong);
        CaseName(LoginFrequence);
        CaseName(UnZipFileFailed);
        CaseName(ModelFileName);
        CaseName(ModelFileLack);
        CaseName(ModelFileAnalysis);
        CaseName(ModelFileNotMatch);
        CaseName(ModelFilePlatform);
        CaseName(IDNotExist);
        CaseName(IDExist);
        CaseName(TimeTemplateNotExist);
        CaseName(TimeTemplateInUse);
        CaseName(TimeTemplateCountLimit);
        CaseName(DefaultCantBeDelete);
        CaseName(DefaultCantBeUpdate);
        CaseName(DefaultCantBeExport);
        CaseName(CameraNotExist);
        CaseName(CameraNotOnline);
        CaseName(CameraCountLimit);
        CaseName(TaskNotExist);
        CaseName(AlgorithmNotExist);
        CaseName(AlgorithmInUse);
        CaseName(TaskTooMuch);
        CaseName(TooMuchAreas);
        CaseName(LackArea);
        CaseName(DatabaseFailed);
        CaseName(MvDebugModel);
        CaseName(ActionReady);
        CaseName(ActionStart);
        CaseName(ActionStop);
        CaseName(VideoResolutionNotSupport);
        CaseName(VideoFormatNotSupport);
        CaseName(DemuxOpenInvalidUrl);
        CaseName(DemuxOpenStreamFail);
        CaseName(DemuxOpenStreamUnauthorized);
        CaseName(DemuxFindStreamFail);
        CaseName(DemuxFindVideoStreamFail);
        CaseName(DemuxInitBsfcFail);
        CaseName(DemuxGetStreamFail);
        CaseName(DemuxStreamStart);
        CaseName(DemuxStreamClosed);
        CaseName(DemuxReadStreamFail);
        CaseName(DemuxNoData);
        CaseName(DecoderColorConvertFailed);
        CaseName(DecoderResizePaddingFailed);
        CaseName(DecoderFrameFailed);
        CaseName(LiveStreamPublishFailed);
        CaseName(LiveStreamReadyTimeout);
        CaseName(LiveStreamStopped);
        CaseName(ImageDecodeFailed);
        CaseName(ImageDownloadFailed);
        CaseName(ImageResolutionInvalid);
        CaseName(ImageContentSizeInvalid);
        CaseName(ImageContentDecryptionFailed);
        CaseName(ImageChannelCountInvalid);
        CaseName(ImageReadFailed);
        CaseName(ImageCatchFailed);
        CaseName(ImageEncodeFailed);
        CaseName(FaceIsNotInTheMiddle);
        CaseName(FaceIsTooSmall);
        CaseName(FaceIsIncomplete);
        CaseName(QualityNotEnough);
        CaseName(GetFeatureFailed);
        CaseName(InternalError);
        CaseName(NoFaceDetected);
        CaseName(ArticlesReidLibCountOverFlow);
        CaseName(ArticlesReidLibOverflow);
        CaseName(ArticlesReidPicSizeIllegal);
        CaseName(ArticlesReidInAllLibOverflow);
        CaseName(ArticlesReidElementNotEmpty);
        CaseName(StrategyNotExist);
        CaseName(NoAuthService);
        CaseName(AuthExpiredService);
        CaseName(AuthServiceCountLimit);
        CaseName(AuthServiceFileAnalysisFailed);
        CaseName(AI_FAILED);
        CaseName(AI_INST_CREATED);
        CaseName(AI_INST_CREATEFAILED);
        CaseName(AI_INST_NOTCREATED);
        CaseName(AI_INIT_PARAMERR);
        CaseName(AI_DETECT_FAILED);
        CaseName(AI_CLASSIFY_FAILED);
        CaseName(AI_LANDMARK_FAILED);
        CaseName(AI_FEATURE_FAILED);
        CaseName(AI_TRACK_FAILED);
        CaseName(AI_TRACK_PARAM_INVALID);
        CaseName(AI_FORWARD_FAILED);
        CaseName(AI_PARSE_OUTPUT_FAILED);
        CaseName(AI_FACE_OUTPUT_OVERFLOW);
        CaseName(AI_PERSON_OUTPUT_OVERFLOW);
        CaseName(AI_HS_OUTPUT_OVERFLOW);
        CaseName(AI_MOUSE_OUTPUT_OVERFLOW);
        CaseName(AI_RUBBISH_OUTPUT_OVERFLOW);
        CaseName(AI_FIRE_OUTPUT_OVERFLOW);
        CaseName(AI_VEHICLE_OUTPUT_OVERFLOW);
        CaseName(OperationNotSupport);
        CaseName(ExistedPersonSerialNumber);
        CaseName(PolygonIntersection);
        CaseName(VcpCheckFailed);
        CaseName(AuthApiCallFailed);
        CaseName(AuthSignVerifyFailed);
        CaseName(AuthQueryFailed);
        CaseName(AuthAlgorithmFailed);
        CaseName(AuthServiceFailed);
        CaseName(AuthPlatFailed);
        CaseName(AuthEmpty);
        CaseName(ActionAlgNotExist);
        CaseName(ActionAlgDownLoadFailed);
        CaseName(ActionAlgGetAtomicCodeList);
        CaseName(ActionAlgCreateFailed);
        CaseName(ActionAlgLoadFailed);
        CaseName(ActionFailed);
        CaseName(ActionAlgArrangeConfigFail);
        default:
            return {};
    }
}
#undef CaseName

}  // namespace cosmo::util
