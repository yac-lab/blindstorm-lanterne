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
// Une Sonde tenue immobile échappe à l'accéléromètre, pas au gyroscope. Un bloc = 5
// échantillons (50 ms) ; sa rotation = écart entre sa moyenne et celle du bloc précédent :
// le décalage du capteur, qui dérive avec la température, s'annule.
//
// Captures du 2026-12-24 (°/s par bloc, une seule personne) :
//   - posée : 0,11 au plus ; en main : médiane sur 1 s de 0,65 au moins, de 0,21 au moins
//     coudes sur la table (avec jusqu'à 5 blocs calmes de suite) ;
//   - coup sur la table : 3,6 au plus pendant 150 ms, 0,7 au plus ensuite, calme en 510 ms ;
//   - prise en main : au moins 2 blocs au-dessus de 2 entre 150 et 500 ms.
//
// Chaque bloc vote : calme -1, rotation +1, rotation franche +firm_votes. Le verdict ne
// change qu'à hold_votes (en main) et à 0 (posée) : autour du seuil, il ne bascule pas d'un
// bloc à l'autre. Ce que la vibration d'un coup explique ne vote pas : des coups rapides ne
// font pas « en main ».
// ============================================================================

struct HandDetectorConfig {
    uint16_t calm_mdps = 200U;  // au plus : bloc calme (0,2 °/s)
    uint16_t firm_mdps = 2000U; // au-delà : rotation franche, jamais la fin d'un coup
    uint8_t firm_votes = 4U;
    uint8_t hold_votes = 12U;   // en main : 0,6 s de rotation, ou 3 blocs francs
    uint8_t max_votes = 20U;    // posée : 1 s de calme après une longue tenue
    uint8_t start_votes = 10U;  // démarrage ou reprise : 0,5 s de calme à prouver
    uint8_t doubt_votes = 2U;   // au-delà : une prise en main se dessine peut-être
    uint32_t impact_ms = 150U;  // après un front piézo : toute rotation est due au coup
    uint32_t ring_ms = 500U;    // puis seulement une rotation non franche
};

class HandDetector {
public:
    explicit HandDetector(const HandDetectorConfig& config = HandDetectorConfig{}) noexcept;

    /// Démarrage ou reprise du capteur : « en main » jusqu'à preuve du calme.
    void reset() noexcept;
    /// Échantillon brut (±250 °/s, 131 LSB par °/s). Vrai si un bloc vient de voter.
    bool feed(int16_t gx, int16_t gy, int16_t gz, uint32_t now_ms) noexcept;
    /// Front piézo, compté comme coup ou non. Un rebond (< impact_ms) ne prolonge rien.
    void notePiezoFront(uint32_t now_ms) noexcept;

    bool inHand() const noexcept { return in_hand_; }
    bool doubtful() const noexcept { return votes_ > cfg_.doubt_votes; }
    /// Blocs calmes consécutifs depuis le dernier front piézo.
    uint8_t calmBlocks() const noexcept { return calm_blocks_; }

private:
    void vote(int64_t rotation_sq, uint32_t now_ms) noexcept;

    HandDetectorConfig cfg_;
    int32_t sum_[3] = {0, 0, 0};
    int32_t prev_sum_[3] = {0, 0, 0};
    uint32_t front_ms_ = 0U;
    uint8_t samples_ = 0U;
    uint8_t votes_ = 0U;
    uint8_t calm_blocks_ = 0U;
    bool has_prev_ = false;
    bool front_seen_ = false;
    bool in_hand_ = true;
};

} // namespace bs::core

#endif // BLINDSTORM_CORE_HAND_DETECTOR_H
