#include <filesystem>
#include <fstream>
#include <functional>

#include "util/NnBackendConstants.h"
#include "util/PathUtil.h"

// clang-format off
#include "catch_amalgamated.hpp"
#include "catch2/trompeloeil.hpp"
// clang-format on
#include "nlohmann/json.hpp"
#ifdef COSMO_NN_USE_CPU_BACKEND
#include "nn/core/shared_resource.h"
#include "nn/device/cpu/cpu_crop_resize_node.h"
#include "nn/device/cpu/cpu_normalize_node.h"
#include "nn/utils/op.h"
#endif
#define private public
#include "service/model/impl/ModelImportExporter.h"
#undef private
#include "support/ScopedPathOverride.h"
#include "util/Exec.h"
#include "util/JsonFileUtil.h"

using namespace cosmo::service;
using namespace cosmo::test;
namespace fs = std::filesystem;

TEST_CASE("ModelImportExporter Tests", "[model]") {
    std::string testRoot = "/tmp/cosmo_test_models";
    fs::remove_all(testRoot);
    cosmo::test::ScopedPathOverride path_override(testRoot + "/udata", testRoot + "/adata");
    ModelImportExporter importExporter;

    std::string testModelDir             = cosmo::path::GetModelPath();
    std::string testPresetDir            = cosmo::path::GetPresetModelPath();
    std::string testTemplateDir          = cosmo::path::GetModelTemplatePath();
    std::string testUploadDir            = cosmo::path::GetModelUploadTmpDir();
    const std::string longExportModelDir = testModelDir + "/" + std::string(129, 'm');
    fs::create_directories(testModelDir);
    fs::create_directories(testPresetDir);
    fs::create_directories(testTemplateDir);
    fs::create_directories(testUploadDir);

    std::ofstream outTemp(testTemplateDir + "/DET.json");
    outTemp
        << "{\"version\":\"1.0\",\"algorithm_code\":\"\",\"models\":[{\"name\":\"\",\"description\":\"\"}]}";
    outTemp.close();

    std::ofstream outTemp2(testTemplateDir + "/qwen3vl.json");
    outTemp2
        << "{\"version\":\"1.0\",\"algorithm_code\":\"\",\"models\":[{\"name\":\"\",\"description\":\"\"}]}";
    outTemp2.close();

    // Setup helper methods
    importExporter.SetHelpers([&]() { return testModelDir; }, [&]() { return testTemplateDir; },
                              [&](const std::string& code) {
                                  if (code == "1234567")
                                      return testModelDir + "/1234567";
                                  if (code == "test_export_model")
                                      return testModelDir + "/test_export_model";
                                  if (code == "preset_export_model")
                                      return testPresetDir + "/preset_export_model";
                                  if (code == "long_export_model")
                                      return longExportModelDir;
                                  return std::string("");
                              },
                              [&]() { return std::string("1234567"); }, [&](const nlohmann::json&) {},
                              [&](const std::string&, const std::string&) {});

#ifndef COSMO_NN_USE_RKNN_BACKEND
    // RKNN P0 intentionally admits only classify/yolov8_det and validates the
    // device model with rknn_init, so a fake qwen3vl payload is not a portable
    // success fixture for that backend.
    SECTION("2.1 AddAtomicModel：验证目录创建、config.json 生成、model.nn 创建") {
        std::string bmodelSrc = testUploadDir + "/source.bmodel";
        std::ofstream out(bmodelSrc);
        out << "fake bmodel";
        out.close();

        std::string tokenizerSrc = testUploadDir + "/tokenizer.json";
        std::ofstream outTok(tokenizerSrc);
        outTok << "{}";
        outTok.close();

        std::vector<cosmo::Model::BmodelFileInfo> bmodelFiles;
        cosmo::Model::BmodelFileInfo info;
        info.filePath = bmodelSrc;
        info.role     = "BM1684X";
        bmodelFiles.push_back(info);

        auto res = importExporter.AddAtomicModel("new_atomic_model", "AtomicName", "qwen3vl", "desc",
                                                 bmodelFiles, "", tokenizerSrc, "", "", "");
        REQUIRE(res == cosmo::util::ErrorEnum::Success);

        std::string expectedDir =
            testModelDir + "/" + std::string(cosmo::util::kNewDirPrefix) + "1234567_AtomicName_V1.0.0";
        REQUIRE(fs::exists(expectedDir));
        REQUIRE(fs::exists(expectedDir + "/config.json"));
        REQUIRE(fs::exists(expectedDir + "/model" + std::string(cosmo::util::kModelFileExt)));

        nlohmann::json doc;
        REQUIRE(cosmo::util::JsonFileUtil::ReadJsonFile(expectedDir + "/config.json", doc) ==
                cosmo::util::ErrorEnum::Success);
        REQUIRE(doc.contains("algorithm_code"));
        REQUIRE(doc["algorithm_code"].get<std::string>() == "1234567");

        fs::remove_all(expectedDir);
        fs::remove(bmodelSrc);
        fs::remove(tokenizerSrc);
    }

    SECTION("OCR character table is required, validated, and copied with a fixed name") {
        std::string bmodelSrc = testUploadDir + "/ocr_source.bmodel";
        std::ofstream(bmodelSrc).close();
        std::vector<cosmo::Model::BmodelFileInfo> bmodelFiles = {{"main", bmodelSrc}};
        std::string resolvedCode;
        std::vector<std::string> bmodelPaths;

        auto result = importExporter.ValidateAddModelInputs("", "OcrModel", "ocr", bmodelFiles, "", "", "",
                                                            resolvedCode, bmodelPaths);
        REQUIRE(result == cosmo::util::ErrorEnum::InvalidParam);

        std::string invalidTable = testUploadDir + "/character_table.json";
        std::ofstream(invalidTable) << "[]";
        result = importExporter.ValidateAddModelInputs("", "OcrModel", "ocr", bmodelFiles, "", "",
                                                       invalidTable, resolvedCode, bmodelPaths);
        REQUIRE(result == cosmo::util::ErrorEnum::InvalidParam);

        std::string characterTable = testUploadDir + "/character_table.txt";
        std::ofstream(characterTable) << "blank\n京\n";
        result = importExporter.ValidateAddModelInputs("", "OcrModel", "ocr", bmodelFiles, "", "",
                                                       characterTable, resolvedCode, bmodelPaths);
        REQUIRE(result == cosmo::util::ErrorEnum::Success);

        std::string modelDir = testModelDir + "/ocr_copy_target";
        fs::create_directories(modelDir);
        result = importExporter.CopyAuxiliaryFiles("ocr", "", "", characterTable, modelDir);
        REQUIRE(result == cosmo::util::ErrorEnum::Success);
        REQUIRE(fs::exists(modelDir + "/character_table.txt"));

        fs::remove_all(modelDir);
        fs::remove(bmodelSrc);
        fs::remove(invalidTable);
    }
#endif

    SECTION("OCR character table config binds the legacy 6624-entry table to 6625 CTC classes") {
        const std::string characterTable = testUploadDir + "/legacy_character_table.txt";
        {
            std::ofstream table(characterTable);
            table << "blank\n";
            for (int index = 1; index < 6624; ++index)
                table << "token_" << index << '\n';
        }

        cosmo::BmodelInfo info;
        info.valid = true;
        cosmo::BmodelNetworkInfo network;
        network.outputs.push_back({"logits", {1, 40, 6625}, 0});
        info.networks.push_back(network);
        nlohmann::json config = {{"models", {{{"params", nlohmann::json::object()}}}}};

        auto result = importExporter.ConfigureOcrCharacterTable(config, {info}, characterTable);
        REQUIRE(result == cosmo::util::ErrorEnum::Success);
        const auto& params = config["models"][0]["params"];
        REQUIRE(params["character_table_file"].get<std::string>() == "character_table.txt");
        REQUIRE(params["ctc_blank_index"].get<int>() == 0);
        REQUIRE(params["ctc_class_count"].get<int>() == 6625);
        REQUIRE(params["ctc_prepend_tokens"].empty());
        REQUIRE(params["ctc_append_tokens"] == nlohmann::json::array({" "}));

        fs::remove(characterTable);
    }

    SECTION("PP-OCR character table prepends blank and appends space for 6625 classes") {
        const std::string characterTable = testUploadDir + "/ppocr_character_table.txt";
        {
            std::ofstream table(characterTable);
            for (int index = 0; index < 6623; ++index)
                table << "token_" << index << '\n';
        }

        cosmo::BmodelInfo info;
        info.valid = true;
        cosmo::BmodelNetworkInfo network;
        network.outputs.push_back({"logits", {1, 40, 6625}, 0});
        info.networks.push_back(network);
        nlohmann::json config = {{"models", {{{"params", nlohmann::json::object()}}}}};

        auto result = importExporter.ConfigureOcrCharacterTable(config, {info}, characterTable);
        REQUIRE(result == cosmo::util::ErrorEnum::Success);
        const auto& params = config["models"][0]["params"];
        REQUIRE(params["ctc_prepend_tokens"] == nlohmann::json::array({""}));
        REQUIRE(params["ctc_append_tokens"] == nlohmann::json::array({" "}));
        REQUIRE(params["ctc_class_count"].get<int>() == 6625);

        fs::remove(characterTable);
    }

    SECTION("OCR character table config rejects mismatched tables and dynamic class dimensions") {
        const std::string characterTable = testUploadDir + "/character_table_exact.txt";
        std::ofstream(characterTable) << "blank\nA\nB\n";
        nlohmann::json config = {{"models", {{{"params", nlohmann::json::object()}}}}};

        cosmo::BmodelInfo matchingInfo;
        matchingInfo.valid = true;
        cosmo::BmodelNetworkInfo matchingNetwork;
        matchingNetwork.outputs.push_back({"logits", {1, 40, 3}, 0});
        matchingInfo.networks.push_back(matchingNetwork);
        auto result = importExporter.ConfigureOcrCharacterTable(config, {matchingInfo}, characterTable);
        REQUIRE(result == cosmo::util::ErrorEnum::Success);
        REQUIRE(config["models"][0]["params"]["ctc_append_tokens"].empty());

        cosmo::BmodelInfo dynamicInfo;
        dynamicInfo.valid = true;
        cosmo::BmodelNetworkInfo dynamicNetwork;
        dynamicNetwork.outputs.push_back({"logits", {1, 40, -1}, 0});
        dynamicInfo.networks.push_back(dynamicNetwork);
        result = importExporter.ConfigureOcrCharacterTable(config, {dynamicInfo}, characterTable);
        REQUIRE(result == cosmo::util::ErrorEnum::InvalidParam);

        std::ofstream(characterTable, std::ios::trunc) << "blank\n";
        result = importExporter.ConfigureOcrCharacterTable(config, {matchingInfo}, characterTable);
        REQUIRE(result == cosmo::util::ErrorEnum::InvalidParam);

        fs::remove(characterTable);
    }

    SECTION("classify ONNX dynamic batch keeps concrete class count") {
        nlohmann::json doc = {
            {"algorithm_code", ""},
            {"version", ""},
            {"model_type", "classify"},
            {"models",
             {{{"name", ""},
               {"description", ""},
               {"max_batch", 1},
               {"inputs", {{{"name", "input"}, {"data_type", 0}, {"shape", {1, 3, 224, 224}}}}},
               {"outputs", {{{"name", "output"}, {"data_type", 0}, {"shape", {1, 1000}}}}}}}}};

        cosmo::BmodelInfo bmodelInfo;
        bmodelInfo.valid = true;
        cosmo::BmodelNetworkInfo network;
        network.name      = "onnx_network";
        network.max_batch = 1;
        network.inputs.push_back({"input", {-1, 3, 224, 224}, 0});
        network.outputs.push_back({"output", {-1, 2}, 0});
        bmodelInfo.networks.push_back(network);

        importExporter.UpdateTemplateConfig(doc, "4208523", "V1.0.0", "falldown", "classify", "desc",
                                            {bmodelInfo}, false, "0-1", "bgr");

        REQUIRE(doc["models"][0]["outputs"][0]["shape"].size() == 2);
        REQUIRE(doc["models"][0]["outputs"][0]["shape"][0].get<int>() == 1);
        REQUIRE(doc["models"][0]["outputs"][0]["shape"][1].get<int>() == 2);
        REQUIRE(doc["labels"].size() == 2);
        REQUIRE(doc["labels"][0]["name"].get<std::string>() == "category0");
        REQUIRE(doc["labels"][1]["name"].get<std::string>() == "category1");
    }

    SECTION("yolov5 ONNX raw head outputs expand single-output template") {
        nlohmann::json doc = {
            {"algorithm_code", ""},
            {"version", ""},
            {"model_type", "yolov5_det"},
            {"models",
             {{{"name", ""},
               {"description", ""},
               {"max_batch", 1},
               {"inputs", {{{"name", "images"}, {"data_type", 0}, {"shape", {1, 3, 640, 640}}}}},
               {"outputs", {{{"name", "output0"}, {"data_type", 0}, {"shape", {1, 25200, 85}}}}},
               {"params",
                {{"input_size", {640, 640}},
                 {"confidence_threshold", 0.1},
                 {"nms_threshold", 0.35},
                 {"top_k", 1000}}}}}}};

        cosmo::BmodelInfo bmodelInfo;
        bmodelInfo.valid = true;
        cosmo::BmodelNetworkInfo network;
        network.name      = "onnx_network";
        network.max_batch = 1;
        network.inputs.push_back({"images", {1, 3, 640, 640}, 0});
        const int classes = GENERATE(1, 80);
        network.outputs.push_back({"head_small", {1, 3, 80, 80, 5 + classes}, 0});
        network.outputs.push_back({"head_medium", {1, 3, 40, 40, 5 + classes}, 0});
        network.outputs.push_back({"head_large", {1, 3, 20, 20, 5 + classes}, 0});
        bmodelInfo.networks.push_back(network);

        importExporter.UpdateTemplateConfig(doc, "4208523", "V1.0.0", "pedestrian", "yolov5_det", "desc",
                                            {bmodelInfo}, false, "0-1", "rgb");

        const auto& model = doc["models"][0];
        REQUIRE(model["outputs"].size() == 3);
        REQUIRE(model["outputs"][0]["name"].get<std::string>() == "head_small");
        REQUIRE(model["outputs"][1]["shape"][2].get<int>() == 40);
        REQUIRE(model["outputs"][2]["shape"][3].get<int>() == 20);
        REQUIRE(model["params"]["use_npu_postprocess"].get<bool>());
        REQUIRE(model["params"]["anchors"].size() == 3);
        REQUIRE(model["params"]["stride"].size() == 3);
        REQUIRE(doc["labels"].size() == classes);
        REQUIRE(doc["labels"].back()["id"] == std::to_string(classes - 1));
        REQUIRE(doc["labels"][0]["threshold"][0].get<double>() == 0.25);
        REQUIRE(doc["labels"][0]["threshold"][1].get<double>() == 0.25);
    }

    SECTION("yolov5 ONNX dynamic single output does not inherit template output shape") {
        nlohmann::json doc = {
            {"algorithm_code", ""},
            {"version", ""},
            {"model_type", "yolov5_det"},
            {"models",
             {{{"name", ""},
               {"description", ""},
               {"max_batch", 1},
               {"inputs", {{{"name", "images"}, {"data_type", 0}, {"shape", {1, 3, 640, 640}}}}},
               {"outputs", {{{"name", "output0"}, {"data_type", 0}, {"shape", {1, 25200, 85}}}}},
               {"params",
                {{"input_size", {640, 640}},
                 {"confidence_threshold", 0.1},
                 {"nms_threshold", 0.35},
                 {"top_k", 1000}}}}}}};

        cosmo::BmodelInfo bmodelInfo;
        bmodelInfo.valid = true;
        cosmo::BmodelNetworkInfo network;
        network.name      = "onnx_network";
        network.max_batch = 1;
        network.inputs.push_back({"images", {-1, 3, 512, 512}, 0});
        network.outputs.push_back({"output", {-1, -1, -1}, 0});
        bmodelInfo.networks.push_back(network);

        importExporter.UpdateTemplateConfig(doc, "4208523", "V1.0.0", "face", "yolov5_det", "desc",
                                            {bmodelInfo}, false, "0-1", "rgb");

        const auto& model = doc["models"][0];
        REQUIRE(model["inputs"][0]["shape"][0].get<int>() == 1);
        REQUIRE(model["inputs"][0]["shape"][2].get<int>() == 512);
        REQUIRE(model["params"]["input_size"][0].get<int>() == 512);
        REQUIRE(model["outputs"][0]["shape"][0].get<int>() == 1);
        REQUIRE(model["outputs"][0]["shape"][1].get<int>() == -1);
        REQUIRE(model["outputs"][0]["shape"][2].get<int>() == -1);
    }

    SECTION("2.2 ImportModel（tar.gz）：验证解压、目录搬迁") {
        // We will create a fake tar.gz. Wait, without a real tar.gz we can't test tar.gz extraction easily
        // unless we use (void)!system("tar -czf ...").
        // Let's create a real tar.gz using system.
        std::string tempArchiveDir = "/tmp/cosmo_test_archive_dir";
        fs::create_directories(tempArchiveDir + "/fake_model");
        std::ofstream outCfg(tempArchiveDir + "/fake_model/config.json");
        outCfg << "{\"modelCode\": \"fake_model\", \"algorithmVersion\": \"1.0.0\"}";
        outCfg.close();

        std::string modelFile = "model" + std::string(cosmo::util::kModelFileExt);
        std::ofstream outNn(tempArchiveDir + "/fake_model/" + modelFile);
        outNn << "fake";
        outNn.close();

        std::string tarFile = testUploadDir + "/test_import.tar.gz";
        std::string cmd     = "cd " + tempArchiveDir + " && tar -czf " + tarFile + " fake_model";
        (void)!system(cmd.c_str());

        auto res = importExporter.ImportModel(tarFile);
        REQUIRE(res == cosmo::util::ErrorEnum::Success);
        REQUIRE(fs::exists(testModelDir + "/fake_model/config.json"));

        fs::remove_all(tempArchiveDir);
        fs::remove_all(testModelDir + "/fake_model");
        fs::remove(tarFile);
    }

    SECTION("2.3 ImportModel（flat 结构）：验证自动包装为标准目录") {
        // Create a flat tar.gz where config.json is at the root of the archive
        std::string tempArchiveDir = "/tmp/cosmo_test_flat_archive_dir";
        fs::create_directories(tempArchiveDir);
        std::ofstream outCfg(tempArchiveDir + "/config.json");
        outCfg << "{\"modelCode\": \"flat_model\", \"algorithmVersion\": \"1.0.0\"}";
        outCfg.close();

        std::string modelFile = "model" + std::string(cosmo::util::kModelFileExt);
        std::ofstream outNn(tempArchiveDir + "/" + modelFile);
        outNn << "fake";
        outNn.close();

        std::string tarFile = testUploadDir + "/flat_import.tar.gz";
        std::string cmd = "cd " + tempArchiveDir + " && tar -czf " + tarFile + " config.json " + modelFile;
        (void)!system(cmd.c_str());

        const auto destination =
            fs::path(testModelDir) / (std::string(cosmo::util::kNewDirPrefix) + "0000000_imported_V1.0.0");
        fs::create_directories(destination);
        std::ofstream(destination / "config.json")
            << R"({"algorithm_code":"0000000","models":[{"name":"previous"}]})";
        std::ofstream(destination / "old-only") << "previous";
        std::ofstream(destination / modelFile) << "old model";
        const auto sibling = fs::path(testModelDir) / "sibling";
        fs::create_directory(sibling);
        std::ofstream(sibling / modelFile) << "sibling";

        auto res = importExporter.ImportModel(tarFile);
        REQUIRE(res == cosmo::util::ErrorEnum::Success);

        REQUIRE(fs::is_regular_file(destination / "config.json"));
        REQUIRE_FALSE(fs::exists(destination / "old-only"));
        std::string payload;
        REQUIRE(std::getline(std::ifstream(destination / modelFile), payload));
        CHECK(payload == "fake");
        REQUIRE(std::getline(std::ifstream(sibling / modelFile), payload));
        CHECK(payload == "sibling");

        fs::remove_all(tempArchiveDir);
        fs::remove_all(testModelDir + "/" + std::string(cosmo::util::kNewDirPrefix) +
                       "0000000_imported_V1.0.0");
        fs::remove(tarFile);
    }

    SECTION("2.4 ExportModelConfig：验证 tar.gz 创建") {
        std::string exportModelDir = testModelDir + "/test_export_model";
        fs::create_directories(exportModelDir);
        std::ofstream outCfg(exportModelDir + "/config.json");
        outCfg << "{\"modelCode\": \"test_export_model\", \"algorithmVersion\": \"1.0.0\"}";
        outCfg.close();

        std::string outPath;
        std::string outName;
        auto res = importExporter.ExportModelConfig("test_export_model", "export_name", outPath, outName);

        REQUIRE(res == cosmo::util::ErrorEnum::Success);
        REQUIRE(fs::exists(outPath));
        REQUIRE(outName.find("test_export_model") != std::string::npos);
        const auto permissions = fs::status(outPath).permissions();
        REQUIRE((permissions & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);

        fs::remove_all(exportModelDir);
        fs::remove(outPath);
    }

    SECTION("ExportModelConfig rejects preset model directories") {
        const std::string presetModelDir = testPresetDir + "/preset_export_model";
        fs::create_directories(presetModelDir);
        std::ofstream(presetModelDir + "/config.json") << "{}";

        std::string outPath;
        std::string outName;
        REQUIRE(importExporter.ExportModelConfig("preset_export_model", "preset", outPath, outName) ==
                cosmo::util::ErrorEnum::DefaultCantBeExport);
        REQUIRE(outPath.empty());
        REQUIRE(outName.empty());
        REQUIRE(fs::is_regular_file(presetModelDir + "/config.json"));
    }

    SECTION("ExportModelConfig accepts managed model directory names up to the importer limit") {
        fs::create_directories(longExportModelDir);
        std::ofstream(longExportModelDir + "/config.json") << "{}";

        std::string outPath;
        std::string outName;
        REQUIRE(importExporter.ExportModelConfig("long_export_model", "long", outPath, outName) ==
                cosmo::util::ErrorEnum::Success);
        REQUIRE(fs::is_regular_file(outPath));
        fs::remove(outPath);
    }

    SECTION("ExportModelConfig rejects unsafe codes and symlink model directories") {
        std::string outPath;
        std::string outName;
        REQUIRE(importExporter.ExportModelConfig("../escape", "export_name", outPath, outName) ==
                cosmo::util::ErrorEnum::InvalidParam);
        REQUIRE(outPath.empty());

        const std::string outsideDir = testRoot + "/outside_model";
        fs::create_directories(outsideDir);
        std::ofstream(outsideDir + "/config.json") << "{}";
        const std::string linkedDir = testModelDir + "/test_export_model";
        fs::create_directory_symlink(outsideDir, linkedDir);

        REQUIRE(importExporter.ExportModelConfig("test_export_model", "export_name", outPath, outName) ==
                cosmo::util::ErrorEnum::InvalidParam);
        REQUIRE(outPath.empty());
        fs::remove(linkedDir);
        fs::remove_all(outsideDir);
    }

    SECTION("managed upload boundary never deletes an external model component") {
        const std::string outsideFile = testRoot + "/outside.bmodel";
        std::ofstream(outsideFile) << "must survive";
        std::vector<cosmo::Model::BmodelFileInfo> files = {{"main", outsideFile}};

        auto result =
            importExporter.AddAtomicModel("", "OutsideModel", "classify", "", files, "", "", "", "", "");
        REQUIRE(result == cosmo::util::ErrorEnum::FileNotExist);
        REQUIRE(fs::exists(outsideFile));

        result = importExporter.ImportModel(outsideFile);
        REQUIRE(result == cosmo::util::ErrorEnum::FileNotExist);
        REQUIRE(fs::exists(outsideFile));
        fs::remove(outsideFile);
    }

    SECTION("flat model import rejects path components from config") {
        const std::string archiveDir = testRoot + "/unsafe_flat_archive";
        fs::create_directories(archiveDir);
        std::ofstream(archiveDir + "/config.json")
            << R"({"algorithm_code":"../../escape","version":"V1.0.0","models":[{"name":"safe"}]})";
        std::ofstream(archiveDir + "/model.bmodel") << "fake";

        const std::string archivePath = testUploadDir + "/unsafe_flat.tar.gz";
        const std::string command =
            "tar -czf " + archivePath + " -C " + archiveDir + " config.json model.bmodel";
        REQUIRE(system(command.c_str()) == 0);

        REQUIRE(importExporter.ImportModel(archivePath) == cosmo::util::ErrorEnum::InvalidParam);
        REQUIRE_FALSE(fs::exists(testRoot + "/escape"));
        REQUIRE(fs::is_empty(testModelDir));
        REQUIRE(fs::is_regular_file(archivePath));

        fs::remove_all(archiveDir);
        fs::remove(archivePath);
    }

    SECTION("model import rejects duplicate names after dot-prefix normalization") {
        const fs::path archive_dir = fs::path(testRoot) / "duplicate_member_archive";
        fs::create_directories(archive_dir);
        std::ofstream(archive_dir / "config.json") << R"({"algorithm_code":"1234567"})";
        std::ofstream(archive_dir / "model.bmodel") << "fake";

        const fs::path archive_path = fs::path(testUploadDir) / "duplicate_member.tar.gz";
        std::string output;
        REQUIRE(cosmo::util::Exec({"tar", "--hard-dereference", "-czf", archive_path.string(), "-C",
                                   archive_dir.string(), "./config.json", "config.json", "model.bmodel"},
                                  output) == 0);

        REQUIRE(importExporter.ImportModel(archive_path.string()) == cosmo::util::ErrorEnum::InvalidParam);
        REQUIRE(fs::is_regular_file(archive_path));

        fs::remove_all(archive_dir);
        fs::remove(archive_path);
    }

    fs::remove_all(testRoot);
}

TEST_CASE("YOLO26 import infers classes from raw channels without adding params", "[model][yolo26]") {
    const int classes    = GENERATE(1, 2, 80);
    const int candidates = GENERATE(1, 3, 8400);
    cosmo::BmodelInfo info;
    info.valid = true;
    cosmo::BmodelNetworkInfo network;
    network.max_batch = 1;
    network.inputs.push_back({"images", {1, 3, 640, 640}, 0});
    network.outputs.push_back({"raw_output", {1, 4 + classes, candidates}, 0});
    info.networks.push_back(network);
    nlohmann::json doc = {{"model_type", "yolo26_det"},
                          {"models",
                           {{{"inputs", {{{"name", "images"}, {"shape", {1, 3, 640, 640}}}}},
                             {"outputs", {{{"name", "output0"}, {"shape", {1, 300, 6}}}}},
                             {"params", {{"top_k", 300}}}}}}};
    ModelImportExporter importer;
    importer.UpdateTemplateConfig(doc, "test", "V1.0.0", "det", "yolo26_det", "", {info}, false, "", "");
    REQUIRE(doc["labels"].size() == classes);
    CHECK(doc["labels"].back()["id"] == std::to_string(classes - 1));
    CHECK(doc["models"][0]["outputs"][0]["shape"] == nlohmann::json::array({1, 4 + classes, candidates}));
    CHECK(doc["models"][0]["outputs"][0]["name"] == "raw_output");
    CHECK_FALSE(doc["models"][0]["params"].contains("raw_output"));
    const auto reloaded = nlohmann::json::parse(doc.dump());
    CHECK(reloaded == doc);
}

TEST_CASE("YOLO26 import retains decoded and unresolved labels and honors overrides", "[model][yolo26]") {
    const auto labels =
        nlohmann::json::array({{{"id", "0"}, {"name", "existing"}, {"threshold", {0.4, 0.4}}}});
    ModelImportExporter importer;
    for (const auto& shape : std::vector<std::vector<int>>{
             {1, 300, 6}, {1, 6, 6}, {1, 84, -1}, {1, -1, 8400}, {1, 4, 8400}, {1, 84}}) {
        nlohmann::json doc = {{"labels", labels}, {"models", {{{"outputs", {{{"shape", shape}}}}}}}};
        importer.UpdateTemplateConfig(doc, "test", "V1.0.0", "det", "yolo26_det", "", {}, false, "", "");
        CHECK(doc["labels"] == labels);
    }
    for (bool raw : {false, true}) {
        nlohmann::json doc = {
            {"labels", labels},
            {"models", {{{"outputs", {{{"shape", {1, 6, 6}}}}}, {"params", {{"raw_output", raw}}}}}}};
        importer.UpdateTemplateConfig(doc, "test", "V1.0.0", "det", "yolo26_det", "", {}, false, "", "");
        CHECK(doc["models"][0]["params"]["raw_output"] == raw);
        if (raw)
            CHECK(doc["labels"].size() == 2);
        else
            CHECK(doc["labels"] == labels);
    }
}

TEST_CASE("YOLO26 import keeps valid ONNX names ahead of generated labels", "[model][yolo26]") {
    cosmo::BmodelInfo info;
    info.valid           = true;
    info.class_names_raw = "{0: 'person', 1: 'vehicle'}";
    nlohmann::json doc   = {{"models", {{{"outputs", {{{"shape", {1, 6, 8400}}}}}}}}};
    ModelImportExporter importer;
    importer.UpdateTemplateConfig(doc, "test", "V1.0.0", "det", "yolo26_det", "", {info}, false, "", "");
    REQUIRE(doc["labels"].size() == 2);
    CHECK(doc["labels"][0]["name"] == "person");
    CHECK(doc["labels"][1]["name"] == "vehicle");
}

TEST_CASE("ONNX class metadata accepts complete Python and JSON dictionaries", "[model][metadata]") {
    struct Example {
        std::string raw;
        std::vector<std::string> expected;
    };
    const std::vector<Example> examples = {
        {R"({1: 'helmet', 0: "worker's head"})", {"worker's head", "helmet"}},
        {R"({0: 'worker\'s head', 1: "say \"hello\"", 2: 'path\\tool'})",
         {"worker's head", "say \"hello\"", "path\\tool"}},
        {R"({0: '安全帽', 1: '人头'})", {"安全帽", "人头"}},
        {R"({0: '\u5b89\u5168\u5e3d', 1: '\U0001f6a7', 2: '\x41\101'})", {"安全帽", "🚧", "AA"}},
        {R"({"0":"worker's head", "1":"安全帽", "2":"\ud83d\ude80"})", {"worker's head", "安全帽", "🚀"}},
        {" \n { 1 : 'with: {punctuation},', 0 : 'first', } \t", {"first", "with: {punctuation},"}},
    };
    ModelImportExporter importer;
    for (const auto& example : examples) {
        CAPTURE(example.raw);
        cosmo::BmodelInfo info;
        info.valid           = true;
        info.class_names_raw = example.raw;
        nlohmann::json doc   = {{"labels", nlohmann::json::array()},
                                {"models", {{{"outputs", {{{"shape", {1, 300, 7}}}}}}}}};
        REQUIRE_NOTHROW(importer.UpdateTemplateConfig(doc, "test", "V1.0.0", "obb", "yolo26_obb_det", "",
                                                      {info}, false, "", ""));
        REQUIRE(doc["labels"].size() == example.expected.size());
        for (size_t i = 0; i < example.expected.size(); ++i) {
            REQUIRE(doc["labels"][i]["id"] == std::to_string(i));
            REQUIRE(doc["labels"][i]["name"] == example.expected[i]);
            REQUIRE(doc["labels"][i]["threshold"] == nlohmann::json::array({0.25, 0.25}));
        }
    }
}

TEST_CASE("Invalid ONNX class metadata never installs a partial label map", "[model][metadata]") {
    const std::vector<std::string> malformed = {
        "",
        "{}",
        "{0: 'ok', 1: broken}",
        "{0: 'ok', 1: 'unfinished}",
        "{0: 'ok', 1: 'broken'quote'}",
        "{0: 'ok', 0: 'duplicate'}",
        R"({"0":"ok", "0":"duplicate"})",
        "{0: 'ok', '00': 'duplicate'}",
        "{0: 'ok', 2: 'missing-one'}",
        "{-1: 'negative'}",
        "{01: 'invalid-integer'}",
        "{2147483648: 'overflow'}",
        "{99999999999999999999999999999999999: 'overflow'}",
        "prefix {0: 'ok'}",
        "{0: 'ok'} trailing",
        "0: 'ok'",
        "{0: 'ok',",
        "{0: 'ok', 1: ['array']}",
        "{0: 'ok', 1.5: 'float'}",
        "{0: 'ok' 1: 'no-comma'}",
        "{0: 'ok',, 1: 'extra-comma'}",
        R"({0: 'ok', 1: '\q'})",
        R"({0: 'ok', 1: '\xGG'})",
        R"({0: 'ok', 1: '\ud800'})",
        R"({0: 'ok', 1: '\U00110000'})",
    };
    const auto fallback =
        nlohmann::json::array({{{"id", "0"}, {"name", "template-label"}, {"threshold", {0.4, 0.4}}}});
    ModelImportExporter importer;
    for (const auto& raw : malformed) {
        CAPTURE(raw);
        cosmo::BmodelInfo info;
        info.valid           = true;
        info.class_names_raw = raw;
        nlohmann::json doc = {{"labels", fallback}, {"models", {{{"outputs", {{{"shape", {1, 300, 7}}}}}}}}};
        REQUIRE_NOTHROW(importer.UpdateTemplateConfig(doc, "test", "V1.0.0", "obb", "yolo26_obb_det", "",
                                                      {info}, false, "", ""));
        REQUIRE(doc["labels"] == fallback);

        doc["models"][0]["outputs"][0]["shape"] = {1, 6, 8400};
        REQUIRE_NOTHROW(importer.UpdateTemplateConfig(doc, "test", "V1.0.0", "det", "yolov8_det", "", {info},
                                                      false, "", ""));
        REQUIRE(doc["labels"].size() == 2);
        REQUIRE(doc["labels"][0]["name"] == "category0");
        REQUIRE(doc["labels"][1]["name"] == "category1");
    }

    cosmo::BmodelInfo invalid_info;
    invalid_info.class_names_raw = "{0: 'unvalidated'}";
    nlohmann::json doc           = {{"labels", fallback}};
    importer.UpdateTemplateConfig(doc, "test", "V1.0.0", "obb", "yolo26_obb_det", "", {invalid_info}, false,
                                  "", "");
    REQUIRE(doc["labels"] == fallback);
}

#ifdef COSMO_NN_USE_CPU_BACKEND
TEST_CASE("CPU classify crop preprocess keeps normalize shape non-zero", "[cwnn][cpu]") {
    cosmo::nn::SharedResource shared;

    cosmo::nn::CropResize crop_op("crop_resize");
    crop_op.type          = "crop";
    crop_op.h_top_crop    = {0.0f};
    crop_op.h_bottom_crop = {0.0f};
    crop_op.w_left_crop   = {0.0f};
    crop_op.w_right_crop  = {0.0f};
    crop_op.dsize         = {224, 224};
    crop_op.color         = {114, 114, 114};

    cosmo::nn::CpuCropResizeNode crop;
    crop.SetMaxBatch(1);
    crop.SetSharedResource(&shared);
    crop.LoadParam(&crop_op);
    REQUIRE(bool(crop.InferTopShapes()));
    REQUIRE(shared.net_input_h == 224);
    REQUIRE(shared.net_input_w == 224);

    cosmo::nn::Normalize normalize_op("normalize");
    normalize_op.mean  = {0.0f, 0.0f, 0.0f};
    normalize_op.scale = 0.00392157f;

    cosmo::nn::CpuNormalizeNode normalize;
    normalize.SetMaxBatch(1);
    normalize.SetSharedResource(&shared);
    normalize.LoadParam(&normalize_op);
    REQUIRE(bool(normalize.InferTopShapesWithBottoms({{1, 224, 224, 3}}, {cosmo::nn::DATA_TYPE_UINT8})));

    auto top_shapes = normalize.GetTopBlobShapes();
    const cosmo::nn::DimsVector expected_shape{1, 3, 224, 224};
    REQUIRE(top_shapes.size() == 1);
    REQUIRE(top_shapes[0] == expected_shape);
}
#endif
