#include "hal/hal_piezo.h"

#include <Arduino.h>

#include "config.h"

#ifdef DISABLED
#undef DISABLED // macro Arduino en conflit avec HalStatus::DISABLED
#endif

namespace bs::hal {

namespace {
constexpr uint32_t kPeriodUs = 1000000U / bs::hw::kPiezoSampleHz;
constexpr uint8_t kMaxSamplesPerCall = 16U; // borne le temps passé par appel de loop()
constexpr uint32_t kMaxLagUs = 10000U;      // au-delà : resynchronisation
} // namespace

HalStatus PiezoAdc::begin() noexcept {
#if BS_FEAT_PIEZO_ADC
    analogReadResolution(12);
    analogSetPinAttenuation(bs::hw::kPinPiezoAdc, ADC_11db);
    pinMode(bs::hw::kPinPiezoAdc, INPUT);
    next_us_ = micros();
    return HalStatus::OK;
#else
    return HalStatus::DISABLED;
#endif
}

bool PiezoAdc::poll(uint32_t now_us, uint16_t& peak) noexcept {
#if BS_FEAT_PIEZO_ADC
    if (static_cast<int32_t>(now_us - next_us_) > static_cast<int32_t>(kMaxLagUs)) {
        next_us_ = now_us; // retard excessif : on abandonne le rattrapage
    }
    for (uint8_t i = 0U; i < kMaxSamplesPerCall; ++i) {
        if (static_cast<int32_t>(micros() - next_us_) < 0) {
            break;
        }
        next_us_ += kPeriodUs;
        const int32_t s16 = static_cast<int32_t>(analogRead(bs::hw::kPinPiezoAdc)) * 16;
        if (!primed_) {
            baseline_x16_ = s16;
            primed_ = true;
        }
        int32_t dev = (s16 - baseline_x16_) / 16;
        if (dev < 0) {
            dev = -dev;
        }
        baseline_x16_ += (s16 - baseline_x16_) / 64; // ligne de base lente (EMA)
        if (static_cast<uint16_t>(dev) > peak_) {
            peak_ = static_cast<uint16_t>(dev);
        }
#if BS_DIAG_TEXT
        if (static_cast<uint16_t>(dev) > diagnostic_peak_) {
            diagnostic_peak_ = static_cast<uint16_t>(dev);
        }
#endif
        if (++count_ >= bs::hw::kPiezoWindowSamples) {
            peak = peak_;
            count_ = 0U;
            peak_ = 0U;
            return true;
        }
    }
#else
    (void)now_us;
    (void)peak;
#endif
    return false;
}

} // namespace bs::hal
