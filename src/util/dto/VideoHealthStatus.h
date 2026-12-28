#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace cosmo {

// Immutable channel snapshot. Durations use steady time, timestamps are Unix milliseconds.
// Picture state is unknown during a transport outage. No image, URL or target data is retained.
struct VideoHealthStatus {
    std::string stream{"idle"};
    std::string picture{"unknown"};
    std::string candidate{"unknown"};
    int64_t streamIndex{-1};
    int64_t lastSampleMs{};
    uint64_t packets{};
    uint64_t decodeInputs{};
    uint64_t decoded{};
    uint64_t samples{};
    uint64_t sampleErrors{};
    uint64_t replaced{};
    double meanLuma{};
    double darkFraction{};
    double brightFraction{};
    double laplacianVariance{};
    double changedFraction{-1};
    std::string referenceState{"disabled"};
    double detailRatio{-1};
    double highFrequencyRatio{-1};
    double lostTextureFraction{-1};
    uint64_t transitions{};
    int64_t changedAtMs{};
    std::string previousStream;
    std::string previousPicture;
    int64_t previousDurationMs{};
};
using VideoHealthStatusPtr = std::shared_ptr<const VideoHealthStatus>;

}  // namespace cosmo
