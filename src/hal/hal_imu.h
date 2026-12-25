#ifndef BLINDSTORM_HAL_IMU_H
#define BLINDSTORM_HAL_IMU_H

#include <stdint.h>

#include "config.h"
#include "core/hal_status.h"
#include "core/hand_detector.h"

namespace bs::hal {

/// Gyroscope brut (±250 °/s : 131 LSB par °/s).
struct GyroRaw {
    int16_t x = 0;
    int16_t y = 0;
    int16_t z = 0;
};

/// Issue d'une interrogation de l'IMU.
enum class ImuPoll : uint8_t {
    None = 0, // rien à lire : échéance, reprise en attente ou erreur I2C isolée
    Sample,   // nouvel échantillon d'un capteur vivant
    Repeated, // relevé identique au précédent : à ne pas transmettre au moteur
    Lost,     // capteur perdu à l'instant (bus muet ou valeurs figées), reprise programmée
};

/// MPU-6050 sur Wire1 (±2 g, ±250 °/s), interrogé à kImuPollHz sans attente active.
/// Après kMaxErrors erreurs I2C consécutives ou 0,5 s de valeurs figées : capteur hors
/// service, puis reprise bornée (Wire1.end() + Wire1.begin() + ré-init). Le délai entre
/// deux tentatives est de 1 s, puis croissant et plafonné tant que le bus ne répond pas.
class ImuMpu6050 {
public:
    HalStatus begin() noexcept;
    /// Accélération en milli-g, à ne lire que pour Sample et Repeated.
    ImuPoll poll(uint32_t now_ms, int16_t& ax_mg, int16_t& ay_mg, int16_t& az_mg) noexcept;
    bool ready() const noexcept { return ready_; }
    /// Gyroscope du dernier échantillon, lu dans la même rafale I2C que l'accélération.
    const GyroRaw& gyro() const noexcept { return gyro_; }
#if BS_DIAG_TEXT
    /// Banc : met le capteur en veille, ses registres se figent (panne du 2026-12-24).
    void sleepForDrill() noexcept;
#endif

private:
    bool initDevice() noexcept;
    bool startBus() noexcept;
    void scheduleRecovery(uint32_t now_ms) noexcept;

    uint32_t next_ms_ = 0U;
    uint32_t retry_ms_ = 0U;
    uint32_t backoff_ms_ = 0U;
    uint8_t errors_ = 0U;
    bool ready_ = false;
    bool bus_ok_ = false;
    GyroRaw gyro_{};
    bs::core::ImuFreezeWatch watch_{};
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_IMU_H
