#include "hal/hal_imu.h"

#include <Arduino.h>
#include <Wire.h>

#include "config.h"

#ifdef DISABLED
#undef DISABLED // macro Arduino en conflit avec HalStatus::DISABLED
#endif

namespace bs::hal {

namespace {
constexpr uint8_t kRegSmplrtDiv = 0x19U;
constexpr uint8_t kRegConfig = 0x1AU;
constexpr uint8_t kRegAccelCfg = 0x1CU;
constexpr uint8_t kRegAccelOut = 0x3BU;
constexpr uint8_t kRegPwrMgmt1 = 0x6BU;
constexpr uint8_t kMaxErrors = 5U;
constexpr uint32_t kRetryMs = 1000U;

bool writeReg(uint8_t reg, uint8_t value) noexcept {
    Wire1.beginTransmission(bs::hw::kMpu6050I2cAddr);
    Wire1.write(reg);
    Wire1.write(value);
    return Wire1.endTransmission() == 0U;
}

// ±2 g : 16384 LSB/g => mg = raw * 1000 / 16384 = raw * 125 / 2048.
[[maybe_unused]] int16_t toMg(int16_t raw) noexcept {
    return static_cast<int16_t>((static_cast<int32_t>(raw) * 125) / 2048);
}
} // namespace

bool ImuMpu6050::initDevice() noexcept {
    return writeReg(kRegPwrMgmt1, 0x00U) &&  // sortie de veille
           writeReg(kRegSmplrtDiv, 0x09U) && // 1 kHz / 10 = 100 Hz (DLPF actif)
           writeReg(kRegConfig, 0x03U) &&    // DLPF ~44 Hz
           writeReg(kRegAccelCfg, 0x00U);    // ±2 g
}

HalStatus ImuMpu6050::begin() noexcept {
#if BS_FEAT_IMU_MPU6050
    Wire1.begin(bs::hw::kPinSensSda, bs::hw::kPinSensScl, bs::hw::kI2cFreqHz);
    Wire1.setTimeOut(bs::hw::kI2cTimeoutMs);
    ready_ = initDevice();
    return ready_ ? HalStatus::OK : HalStatus::BUS_ERR;
#else
    return HalStatus::DISABLED;
#endif
}

bool ImuMpu6050::poll(uint32_t now_ms, int16_t& ax_mg, int16_t& ay_mg, int16_t& az_mg) noexcept {
#if BS_FEAT_IMU_MPU6050
    if (static_cast<int32_t>(now_ms - next_ms_) < 0) {
        return false;
    }
    if (!ready_) {
        if (static_cast<int32_t>(now_ms - retry_ms_) < 0) {
            return false;
        }
        retry_ms_ = now_ms + kRetryMs;
        ready_ = initDevice();
        errors_ = 0U;
        return false;
    }
    next_ms_ = now_ms + (1000U / bs::hw::kImuPollHz);

    Wire1.beginTransmission(bs::hw::kMpu6050I2cAddr);
    Wire1.write(kRegAccelOut);
    if (Wire1.endTransmission(false) != 0U || Wire1.requestFrom(bs::hw::kMpu6050I2cAddr, static_cast<uint8_t>(6U)) != 6U) {
        if (++errors_ >= kMaxErrors) {
            ready_ = false; // le capteur est considéré perdu : ré-init différée
            retry_ms_ = now_ms + kRetryMs;
        }
        return false;
    }
    errors_ = 0U;
    uint8_t b[6];
    for (uint8_t& v : b) {
        v = static_cast<uint8_t>(Wire1.read());
    }
    ax_mg = toMg(static_cast<int16_t>((b[0] << 8) | b[1]));
    ay_mg = toMg(static_cast<int16_t>((b[2] << 8) | b[3]));
    az_mg = toMg(static_cast<int16_t>((b[4] << 8) | b[5]));
    return true;
#else
    (void)now_ms; (void)ax_mg; (void)ay_mg; (void)az_mg;
    return false;
#endif
}

} // namespace bs::hal
