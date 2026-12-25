#ifndef BLINDSTORM_CORE_HAND_DETECTOR_H
#define BLINDSTORM_CORE_HAND_DETECTOR_H

#include <stdint.h>

#include "config.h"

namespace bs::core {

// ============================================================================
// Capteur vivant ou figé, à vérifier avant tout le reste : après une microcoupure, le
// MPU-6050 revient en veille. Il répond encore sur le bus, mais ses registres ne changent
// plus (souvent nuls), et la Sonde paraît posée quoi qu'il arrive.
//
// Vivant, son bruit change toujours au moins un des six axes : jamais plus de 2 relevés
// identiques de suite sur 54 000 (captures du 2026-12-24).
// ============================================================================
class ImuFreezeWatch {
public:
    static constexpr uint8_t kFrozenSamples = bs::hw::kImuPollHz / 2U; // 0,5 s

    enum class Verdict : uint8_t {
        Live = 0, // relevé différent du précédent : il peut servir
        Repeated, // identique, ou premier relevé : ne prouve rien, à ne pas transmettre
        Frozen,   // identique depuis kFrozenSamples relevés : capteur à réinitialiser
    };

    /// Relevé brut : accélération puis gyroscope.
    Verdict check(const int16_t (&raw)[6]) noexcept;
    /// Capteur perdu ou relancé : il doit prouver de nouveau qu'il est vivant.
    void reset() noexcept { *this = ImuFreezeWatch{}; }

private:
    int16_t prev_[6] = {0, 0, 0, 0, 0, 0};
    uint8_t repeats_ = 0U;
    bool has_prev_ = false;
};

// ============================================================================
// « Sonde en main » ou posée, d'après le gyroscope — machine à états pure.
//
// Une Sonde posée vibre autour de sa position, même sous des coups violents ; une Sonde prise
// en main change d'orientation. Un bloc = 5 échantillons (50 ms).
//   - Posée : nous suivons l'angle parcouru ces dernières secondes ; au-delà de lift_mdeg,
//     elle est en main. La vitesse trompe : un coup fort atteint 19 °/s, plus qu'une main.
//   - En main : un bloc est calme si sa rotation ne varie presque pas depuis le précédent (le
//     décalage du capteur, qui dérive avec la température, s'annule). Calme -1, sinon +1 ; à
//     0, elle est reposée. Tenue immobile, elle n'y arrive jamais.
//
// Captures des 2026-12-24 et 2026-12-25, une seule personne :
//   - posée, 35 coups dont 14 forts : 0,6° au plus ; 0,7° en répétant ces coups 15 s de suite ;
//   - 8 prises en main : au moins 3,5°, et 1° dépassé en 0,25 à 0,75 s ;
//   - tenue immobile : au plus 5 blocs calmes de suite, coudes sur la table.
// ============================================================================

struct HandDetectorConfig {
    uint16_t calm_mdps = 200U;  // au plus : bloc calme (0,2 °/s)
    uint16_t lift_mdeg = 1000U; // posée : au-delà de 1°, prise en main
    uint8_t max_votes = 20U;    // en main : 1 s de calme net pour la dire reposée
    uint8_t start_votes = 10U;  // démarrage ou reprise : 0,5 s de calme à prouver
};

class HandDetector {
public:
    explicit HandDetector(const HandDetectorConfig& config = HandDetectorConfig{}) noexcept;

    /// Démarrage ou reprise du capteur : « en main » jusqu'à preuve du calme.
    void reset() noexcept;
    /// Échantillon brut (±250 °/s, 131 LSB par °/s). Vrai si un bloc vient d'être jugé.
    bool feed(int16_t gx, int16_t gy, int16_t gz) noexcept;

    bool inHand() const noexcept { return in_hand_; }
    /// Posée, mais déjà à plus de la moitié de la limite : un lever se dessine peut-être.
    bool doubtful() const noexcept { return doubtful_; }

private:
    void trackAngle() noexcept;
    void voteCalm(bool calm) noexcept;

    HandDetectorConfig cfg_;
    int32_t sum_[3] = {0, 0, 0};
    int32_t prev_sum_[3] = {0, 0, 0};
    int32_t rest_[3] = {0, 0, 0};   // somme d'un bloc au repos : décalage du capteur
    int32_t turned_[3] = {0, 0, 0}; // angle parcouru, en LSB x échantillons
    uint8_t samples_ = 0U;
    uint8_t votes_ = 0U;
    bool has_prev_ = false;
    bool in_hand_ = true;
    bool doubtful_ = false;
};

} // namespace bs::core

#endif // BLINDSTORM_CORE_HAND_DETECTOR_H
