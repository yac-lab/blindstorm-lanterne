// Généré par station/tools/train_ml_v2_candidate.py.
#pragma once
#include "core/tinyml_classifier.h"

namespace bs::core {
inline TinyMlResult classifyRadarV2(const std::array<uint16_t, kLd2420GateCount>& gates) noexcept {
    static_assert(kLd2420GateCount == 16U);
    if (gates[2U] < 292U) {
        return {RadarClass::Absent, 0U, true};
    }
    if (gates[3U] <= 589U) {
        if (gates[2U] <= 17646U) {
            if (gates[4U] <= 499U) {
                return {RadarClass::Static, 99U, true};
            }
            return {RadarClass::Static, 79U, true};
        }
        if (gates[4U] <= 275U) {
            return {RadarClass::Static, 67U, true};
        }
        return {RadarClass::Dynamic, 87U, true};
    }
    if (gates[3U] <= 1395U) {
        if (gates[4U] <= 456U) {
            return {RadarClass::Dynamic, 97U, true};
        }
        return {RadarClass::Dynamic, 60U, true};
    }
    return {RadarClass::Dynamic, 100U, true};
}
} // namespace bs::core
