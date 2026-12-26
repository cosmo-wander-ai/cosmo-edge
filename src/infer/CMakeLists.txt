add_library(cosmo_infer OBJECT
    AiClassifierForward.cc
    AiClassifierUnify.cc            AiClassifierUnify.h
    AiCommon.cc                     AiCommon.h
    AiCommonHelper.cc
    AiComponment.cc                 AiComponment.h
    AiDetectInterface.cc            AiDetectInterface.h
    AiDetectorUnify.cc              AiDetectorUnify.h
    AiLandmarkInterface.cc          AiLandmarkInterface.h
    AiLandmarkerUnify.cc            AiLandmarkerUnify.h
    AiOcrWordClassifierUnify.cc     AiOcrWordClassifierUnify.h
    AiRecognizerInterface.cc        AiRecognizerInterface.h
    AiRecognizerUnify.cc            AiRecognizerUnify.h
    AiTrackerUnify.cc               AiTrackerUnify.h
    BmodelTool.cc                   BmodelTool.h
    DinoDetectorUnify.cc            DinoDetectorUnify.h
    InferPoolTypes.h
    SecondaryClassifier.cc          SecondaryClassifier.h
    OpenAiVlmClient.cc             OpenAiVlmClient.h
    Qwen3VLUnify.cc                 Qwen3VLUnify.h
    Sam2SegmenterUnify.cc           Sam2SegmenterUnify.h
)

# Project headers
target_include_directories(cosmo_infer PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cosmo_infer PRIVATE cosmo_common)

# Backend link dependencies used by AiComponment.cc and BmodelTool.cc
if(COSMO_NN_USE_SOPHON_BACKEND)
    target_link_libraries(cosmo_infer PRIVATE bmlib bmcv)
endif()

if(COSMO_NN_USE_CPU_BACKEND)
    target_link_libraries(cosmo_infer PRIVATE onnxruntime)
endif()

if(COSMO_NN_USE_AXERA_BACKEND)
    target_sources(cosmo_infer PRIVATE AxeraCascade.cc AxeraCascadeModel.h)
    target_link_libraries(cosmo_infer PRIVATE axera_sys axera_engine)
endif()

if(COSMO_NN_USE_RKLLM_BACKEND)
    target_sources(cosmo_infer PRIVATE RkllmVlmBackend.cc RkllmVlmBackend.h VlmEvaluationImage.h)
    set_source_files_properties(RkllmVlmBackend.cc PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
    target_link_libraries(cosmo_infer PRIVATE rknnrt rkllmrt)
    if(COSMO_MODEL_GUARD)
        target_compile_definitions(cosmo_infer PRIVATE COSMO_HAS_MODEL_GUARD=1)
        target_link_libraries(cosmo_infer PRIVATE ${COSMO_MODEL_GUARD_LINK_TARGET})
    endif()
elseif(COSMO_NN_USE_RKNN_BACKEND)
    target_link_libraries(cosmo_infer PRIVATE rknnrt)
endif()
