// Offline driver. Pipe packed gray8 samples in temporal order, one stream per invocation.
#include <charconv>
#include <cstdint>
#include <iostream>
#include <nlohmann/json.hpp>
#include <string_view>
#include <vector>

#include "flow/video/VideoHealthAnalyzer.h"

namespace {
using cosmo::video_health::Finding;

const char* Label(Finding finding) {
    switch (finding) {
        case Finding::kUnknown:
            return "unknown";
        case Finding::kNoFinding:
            return "clear";
        case Finding::kBlack:
            return "black";
        case Finding::kWhite:
            return "white";
        case Finding::kSuspectedFreeze:
            return "suspected_freeze";
        case Finding::kUnderexposed:
            return "underexposed";
        case Finding::kOverexposed:
            return "overexposed";
        case Finding::kObstruction:
            return "obstruction";
        case Finding::kBlur:
            return "blur";
    }
    return "unknown";
}

bool Integer(std::string_view arg, int& value) {
    auto end    = arg.data() + arg.size();
    auto result = std::from_chars(arg.data(), end, value);
    return result.ec == std::errc() && result.ptr == end;
}

int Usage() {
    std::cerr << "Usage: replay WIDTH HEIGHT PERIOD_MS [--reference-first] [--exclude X Y W H]... < gray8\n";
    return 2;
}
}  // namespace

int main(int argc, char** argv) {
    int width = 0, height = 0, period = 0;
    if (argc < 4 || !Integer(argv[1], width) || !Integer(argv[2], height) || !Integer(argv[3], period) ||
        width < 64 || width > 4096 || height < 32 || height > 4096 || period < 1 || period > 60000) {
        return Usage();
    }
    bool reference_first = false;
    std::vector<cosmo::video_health::Exclusion> exclusions;
    for (int i = 4; i < argc; ++i) {
        const std::string_view flag(argv[i]);
        if (flag == "--reference-first") {
            reference_first = true;
        } else if (flag == "--exclude" && argc - i >= 5) {
            cosmo::video_health::Exclusion area;
            if (!Integer(argv[i + 1], area.x) || !Integer(argv[i + 2], area.y) ||
                !Integer(argv[i + 3], area.width) || !Integer(argv[i + 4], area.height)) {
                return Usage();
            }
            exclusions.push_back(area);
            i += 4;
        } else {
            return Usage();
        }
    }

    cosmo::video_health::Timing timing;
    timing.max_gap_ms = 2 * period;
    cosmo::video_health::VideoHealthAnalyzer analyzer(exclusions, timing);
    std::vector<uint8_t> pixels(width * height);
    const cosmo::video_health::LumaFrame frame{pixels.data(), pixels.size(), width, height,
                                               static_cast<size_t>(width)};
    int64_t time_ms = 0;
    while (std::cin.read(reinterpret_cast<char*>(pixels.data()), pixels.size())) {
        if (time_ms == 0 && reference_first && !analyzer.SetReference(frame)) {
            std::cerr << "Unusable reference frame\n";
            return 1;
        }
        const auto result = analyzer.Analyze(frame, time_ms);
        if (result.candidate == Finding::kUnknown) {
            std::cerr << "Invalid sample or exclusions at " << time_ms << " ms\n";
            return 1;
        }
        const auto& m = result.metrics;
        nlohmann::json row{{"time_ms", time_ms},
                           {"candidate", Label(result.candidate)},
                           {"confirmed", Label(result.confirmed)},
                           {"mean", m.mean},
                           {"dark_fraction", m.dark_fraction},
                           {"bright_fraction", m.bright_fraction},
                           {"flat_fraction", m.flat_fraction},
                           {"gradient", m.normalized_gradient},
                           {"laplacian_variance", m.laplacian_variance}};
        if (m.changed_fraction) {
            row["changed_fraction"] = *m.changed_fraction;
        }
        if (m.lost_texture_fraction) {
            row["lost_texture_fraction"] = *m.lost_texture_fraction;
        }
        if (m.detail_ratio) {
            row["detail_ratio"]         = *m.detail_ratio;
            row["high_frequency_ratio"] = *m.high_frequency_ratio;
        }
        std::cout << row.dump() << '\n';
        time_ms += period;
    }
    if (time_ms == 0 || !std::cin.eof() || std::cin.gcount() != 0) {
        std::cerr << "Expected complete gray8 frames\n";
        return 1;
    }
    return 0;
}
