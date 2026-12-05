#ifndef BLINDSTORM_HAL_IMU_H
#define BLINDSTORM_HAL_IMU_H

#include <stdint.h>

#include "core/hal_status.h"

namespace bs::hal {

/// MPU-6050 sur Wire1 (±2 g), interrogé à kImuPollHz sans attente active.
class ImuMpu6050 {
public:
    HalStatus begin() noexcept;
    /// Vrai si un nouvel échantillon (en milli-g) est disponible.
    bool poll(uint32_t now_ms, int16_t& ax_mg, int16_t& ay_mg, int16_t& az_mg) noexcept;
    bool ready() const noexcept { return ready_; }

private:
    bool initDevice() noexcept;

    uint32_t next_ms_ = 0U;
    uint32_t retry_ms_ = 0U;
    uint8_t errors_ = 0U;
    bool ready_ = false;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_IMU_H
