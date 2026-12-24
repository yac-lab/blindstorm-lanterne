#ifndef BLINDSTORM_HAL_IMU_H
#define BLINDSTORM_HAL_IMU_H

#include <stdint.h>

#include "config.h"
#include "core/hal_status.h"

namespace bs::hal {

#if BS_DIAG_TEXT
/// Gyroscope brut (±250 °/s, réglage par défaut du MPU-6050 : 131 LSB par °/s).
struct GyroRaw {
    int16_t x = 0;
    int16_t y = 0;
    int16_t z = 0;
};
#endif

/// MPU-6050 sur Wire1 (±2 g), interrogé à kImuPollHz sans attente active.
/// Après kMaxErrors erreurs I2C consécutives : capteur hors service, puis reprise
/// bornée (Wire1.end() + Wire1.begin() + ré-init) avec délai croissant plafonné.
class ImuMpu6050 {
public:
    HalStatus begin() noexcept;
    /// Vrai si un nouvel échantillon (en milli-g) est disponible.
    bool poll(uint32_t now_ms, int16_t& ax_mg, int16_t& ay_mg, int16_t& az_mg) noexcept;
    bool ready() const noexcept { return ready_; }
#if BS_DIAG_TEXT
    /// Gyroscope du dernier échantillon, lu dans la même rafale I2C que l'accélération.
    const GyroRaw& gyro() const noexcept { return gyro_; }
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
#if BS_DIAG_TEXT
    GyroRaw gyro_{};
#endif
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_IMU_H
