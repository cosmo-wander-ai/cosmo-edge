#pragma once

#include <charconv>
#include <vector>

#include "util/MsgDynamicElement.h"

namespace cosmo::video_health {

struct Options {
    int sensitivity{2};
    int maskTop{};
    int maskBottom{};
    int reference{};

    // Only these keys belong to the shared channel sampler. Unrelated tasks
    // on the same decoder must leave the sampler's configuration intact.
    bool Apply(const std::vector<MsgDynamicKeyValue>& params) {
        auto next = *this;
        for (const auto& param : params) {
            const auto& key = param.key.ToRefString();
            if (key != "param.healthSensitivity" && key != "param.healthMaskTop" &&
                key != "param.healthMaskBottom" && key != "param.healthReference")
                continue;
            const auto value = param.value.ToString();
            int n{};
            const auto end    = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, n);
            if (parsed.ec != std::errc{} || parsed.ptr != end)
                return false;
            if (key == "param.healthSensitivity") {
                if (n < 1 || n > 3)
                    return false;
                next.sensitivity = n;
            } else if (key == "param.healthReference") {
                if (n != 0 && n != 1)
                    return false;
                next.reference = n;
            } else {
                if (n < 0 || n > 30)
                    return false;
                (key == "param.healthMaskTop" ? next.maskTop : next.maskBottom) = n;
            }
        }
        *this = next;
        return true;
    }
};
}  // namespace cosmo::video_health
