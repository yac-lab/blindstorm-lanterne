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
    return Serial1.readBytes(out, n);
#else
    (void)out;
    (void)cap;
    return 0U;
#endif
}

} // namespace bs::hal
