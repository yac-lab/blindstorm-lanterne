#include "core/tinyml_classifier.h"

namespace bs::core {

namespace {

// Seuils entiers : les énergies et distances sont des uint16_t, donc les seuils
// flottants scikit-learn (104,5 ; 292,5 ; 88,5 ; 83,5 ; 6752,5) se tronquent sans perte.
constexpr uint16_t kDistFarCm = 104U;
constexpr uint16_t kDistStaticCm = 88U;
constexpr uint16_t kDistNearCm = 83U;
constexpr uint16_t kGate3Low = 292U;
constexpr uint16_t kGate2Absent = 6752U;

constexpr TinyMlResult makeResult(RadarClass cls, uint8_t pct) noexcept {
    return TinyMlResult{cls, pct, true};
}

} // namespace

TinyMlResult classifyRadarFeatures(uint16_t dist_cm,
                                   const std::array<uint16_t, kLd2420GateCount>& gates) noexcept {
    if (dist_cm <= kDistFarCm) {
        if (gates[3] <= kGate3Low) {
            if (dist_cm <= kDistStaticCm) {
                return makeResult(RadarClass::Static, 99U);  // feuille 3 : 161/162
            }
            return makeResult(RadarClass::Dynamic, 100U);    // feuille 4 : 2/2
        }
        if (dist_cm <= kDistNearCm) {
            return makeResult(RadarClass::Dynamic, 67U);     // feuille 6 : 56/83
        }
        return makeResult(RadarClass::Dynamic, 98U);         // feuille 7 : 117/119
    }
    if (gates[2] <= kGate2Absent) {
        return makeResult(RadarClass::Absent, 100U);         // feuille 9 : 191/191
    }
    return makeResult(RadarClass::Dynamic, 100U);            // feuille 10 : 14/14
}

TinyMlResult classifyRadarReading(const RadarReading& reading) noexcept {
    if (!reading.has_gate_energies) {
        return TinyMlResult{};
    }
    return classifyRadarFeatures(reading.distance_cm, reading.gate_energies);
}

} // namespace bs::core
