#include "hal/hal_radar.h"

#include <Arduino.h>

#include "config.h"

#ifdef DISABLED
#undef DISABLED // macro Arduino en conflit avec HalStatus::DISABLED
#endif

namespace bs::hal {

HalStatus RadarUart::begin() noexcept {
#if BS_FEAT_RADAR_LD2420
    Serial1.setRxBufferSize(512U);
    Serial1.begin(bs::hw::kRadarBaud, SERIAL_8N1, bs::hw::kPinRadarRx, bs::hw::kPinRadarTx);
    Serial1.setTimeout(0U); // aucune API Stream ne doit attendre
    return HalStatus::OK;
#else
    return HalStatus::DISABLED;
#endif
}

size_t RadarUart::read(uint8_t* out, size_t cap) noexcept {
#if BS_FEAT_RADAR_LD2420
    const int avail = Serial1.available();
    if (avail <= 0 || out == nullptr || cap == 0U) {
        return 0U;
    }
    size_t n = static_cast<size_t>(avail);
    if (n > cap) {
        n = cap;
    }
    // Lecture octet par octet des seules données déjà reçues : délai nul garanti.
    size_t got = 0U;
    while (got < n) {
        const int b = Serial1.read();
        if (b < 0) {
            break;
        }
        out[got++] = static_cast<uint8_t>(b);
    }
    return got;
#else
    (void)out;
    (void)cap;
    return 0U;
#endif
}

size_t RadarUart::write(const uint8_t* data, size_t len) noexcept {
#if BS_FEAT_RADAR_LD2420
    if (data == nullptr || len == 0U ||
        Serial1.availableForWrite() < static_cast<int>(len)) {
        return 0U;
    }
    return Serial1.write(data, len);
#else
    (void)data;
    (void)len;
    return 0U;
#endif
}

} // namespace bs::hal
