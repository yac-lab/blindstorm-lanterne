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
constexpr uint16_t kAdcMax = 4095U;         // 12 bits
constexpr uint16_t kRailMarginCounts = 8U;  // marge d'écrêtage aux rails 0 / 4095
} // namespace

HalStatus PiezoAdc::begin() noexcept {
#if BS_FEAT_PIEZO_ADC
    analogReadResolution(12);
    // Une première conversion attache la broche au pilote ADC (canal initialisé) ;
    // l'atténuation n'est appliquée qu'ensuite. Pas de pinMode() : il détacherait l'ADC.
    (void)analogRead(bs::hw::kPinPiezoAdc);
    analogSetPinAttenuation(bs::hw::kPinPiezoAdc, ADC_11db);
    (void)analogRead(bs::hw::kPinPiezoAdc);
    next_us_ = micros();
    return HalStatus::OK;
#else
    return HalStatus::DISABLED;
#endif
}

bool PiezoAdc::poll(uint32_t now_us, uint16_t& peak, bool& clipped, uint16_t& level) noexcept {
#if BS_FEAT_PIEZO_ADC
    if (static_cast<int32_t>(now_us - next_us_) > static_cast<int32_t>(kMaxLagUs)) {
        // Échantillons perdus : la fenêtre n'est plus continue, nous l'abandonnons.
        next_us_ = now_us;
        if (count_ > 0U) {
            ++dropped_windows_;
        }
        count_ = 0U;
        sum_ = 0U;
        peak_ = 0U;
        clipped_ = false;
    }
    for (uint8_t i = 0U; i < kMaxSamplesPerCall; ++i) {
        if (static_cast<int32_t>(micros() - next_us_) < 0) {
            break;
        }
        next_us_ += kPeriodUs;
        const uint16_t raw = static_cast<uint16_t>(analogRead(bs::hw::kPinPiezoAdc));
        if (raw <= kRailMarginCounts || raw >= (kAdcMax - kRailMarginCounts)) {
            clipped_ = true;
        }
        sum_ += raw;
        const int32_t s16 = static_cast<int32_t>(raw) * 16;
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
            clipped = clipped_;
            level = static_cast<uint16_t>(sum_ / bs::hw::kPiezoWindowSamples);
            count_ = 0U;
            sum_ = 0U;
            peak_ = 0U;
            clipped_ = false;
            return true;
        }
    }
#else
    (void)now_us;
    (void)peak;
    (void)clipped;
    (void)level;
#endif
    return false;
}

} // namespace bs::hal
