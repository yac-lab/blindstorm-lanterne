// Généré par station/tools/train_ml_v2_candidate.py.
#pragma once
#include "core/tinyml_classifier.h"

namespace bs::core {
inline TinyMlResult classifyRadarV2(const std::array<uint16_t, kLd2420GateCount>& gates) noexcept {
    static_assert(kLd2420GateCount == 16U);
    uint32_t peak = 0U, minimum = UINT16_MAX, total = 0U, near = 0U;
    for (size_t i = 2U; i < gates.size(); ++i) {
        const uint32_t e = gates[i];
        total += e;
        if (i < 8U) { near += e; }
        if (e > peak) { peak = e; }
        if (e < minimum) { minimum = e; }
    }
    [[maybe_unused]] const uint32_t near_permille = total ? 1000U * near / total : 0U;
    [[maybe_unused]] const uint32_t spread = peak - minimum;
    if (peak < 314U) {
        return {RadarClass::Absent, 0U, true};
    }
    if (total <= 18819U) {
        if (total <= 8017U) {
            if (total <= 2860U) {
                return {RadarClass::Static, 100U, true};
            }
            return {RadarClass::Static, 87U, true};
        }
        if (peak <= 8657U) {
            return {RadarClass::Dynamic, 73U, true};
        }
        return {RadarClass::Static, 71U, true};
    }
    if (total <= 27034U) {
        if (peak <= 21789U) {
            return {RadarClass::Dynamic, 90U, true};
        }
        return {RadarClass::Static, 58U, true};
    }
    if (near_permille <= 993U) {
        return {RadarClass::Dynamic, 83U, true};
    }
    return {RadarClass::Dynamic, 98U, true};
}
} // namespace bs::core
