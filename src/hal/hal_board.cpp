#include "hal/hal_board.h"

#include <Arduino.h>
#include <Wire.h>

#include "config.h"

#ifdef DISABLED
#undef DISABLED // macro Arduino en conflit avec HalStatus::DISABLED
#endif

namespace bs::hal {

void boardInit() noexcept {
    // Vext reste alimenté en permanence (BS_VEXT_CUT_ALLOWED == 0) : le FEM/PA
    // KCT8103L en dépend peut-être. Nous ne le mettons jamais à HIGH.
    pinMode(bs::hw::kPinVextCtrl, OUTPUT);
    digitalWrite(bs::hw::kPinVextCtrl, bs::hw::kVextActiveLow ? LOW : HIGH);

#if BS_FEAT_OLED == 0
    // Séquence de réveil confirmée (unité #2) puis extinction logicielle 0xAE.
    // Appelée uniquement dans setup() : les attentes ne bloquent pas loop().
    delay(bs::hw::kOledVextSettleMs);
    pinMode(bs::hw::kPinOledRst, OUTPUT);
    digitalWrite(bs::hw::kPinOledRst, LOW);
    delay(5);
    digitalWrite(bs::hw::kPinOledRst, HIGH);
    delay(5);
    Wire.begin(bs::hw::kPinOledSda, bs::hw::kPinOledScl, bs::hw::kI2cFreqHz);
    Wire.setTimeOut(bs::hw::kI2cTimeoutMs);
    Wire.beginTransmission(bs::hw::kOledI2cAddr);
    Wire.write(static_cast<uint8_t>(0x00U)); // octet de contrôle : commande
    Wire.write(static_cast<uint8_t>(0xAEU)); // SSD1306_DISPLAYOFF
    (void)Wire.endTransmission();
    Wire.end();
#endif
}

} // namespace bs::hal
