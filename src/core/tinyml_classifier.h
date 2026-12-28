#ifndef BLINDSTORM_CORE_TINYML_CLASSIFIER_H
#define BLINDSTORM_CORE_TINYML_CLASSIFIER_H

#include <stdint.h>

#include <array>

#include "core/ld2420_parser.h"

namespace bs::core {

// ============================================================================
// Classifieur TinyML radar par défaut — arbre de décision figé (profondeur 3, 11 nœuds,
// 6 feuilles) issu de station/tools/retrain_and_export.py (DecisionTreeClassifier,
// random_state=42) sur les 571 trames de data/radar_bench/.
// Exactitude : 93,17 % en validation croisée (5 blocs), 94,75 % en
// ré-substitution. Fonction pure : aucun état, aucune allocation, déterministe.
//
//  dist_cm <= 104
//  |-- g3 <= 292
//  |   |-- dist_cm <= 88 -> Static  (99 %)
//  |   `-- sinon         -> Dynamic (100 %)
//  `-- g3 > 292
//      |-- dist_cm <= 83 -> Dynamic (67 %)
//      `-- sinon         -> Dynamic (98 %)
//  dist_cm > 104
//  |-- g2 <= 6752        -> Absent  (100 %)
//  `-- sinon             -> Dynamic (100 %)
// ============================================================================

enum class RadarClass : uint8_t {
    Absent = 0,
    Static = 1,
    Dynamic = 2,
};

struct TinyMlResult {
    RadarClass cls = RadarClass::Absent;
    uint8_t confidence_pct = 0U; // Pureté de feuille, ou 0 pour le rejet énergétique v2
    bool valid = false;          // Faux si les énergies des portes sont indisponibles
};

/// Le modèle par défaut utilise la distance (cm). BLINDSTORM_ML_V2 utilise les portes seules.
TinyMlResult classifyRadarFeatures(uint16_t dist_cm,
                                   const std::array<uint16_t, kLd2420GateCount>& gates) noexcept;

/// Idem sur une lecture du parseur ; `valid == false` si `!has_gate_energies`.
TinyMlResult classifyRadarReading(const RadarReading& reading) noexcept;

} // namespace bs::core

#endif // BLINDSTORM_CORE_TINYML_CLASSIFIER_H
