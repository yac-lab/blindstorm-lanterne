#ifndef BLINDSTORM_HAL_OLED_H
#define BLINDSTORM_HAL_OLED_H

#include <stdint.h>

namespace bs::hal {

/// OLED interne Heltec (SSD1306/SSD1315 128x64, I2C 0x3C sur Wire, GPIO17/18).
/// Écran éteint (0xAE) en fonctionnement normal, Vext toujours alimenté : nous ne
/// l'allumons que pendant un balayage RF à la demande pour afficher la phase.
/// Pilote texte minimal (police 5x7 statique, aucune allocation) ; chaque transaction
/// I2C est bornée par un délai court. Écran absent : chaque appel échoue sans bloquer.
class ScanOled {
public:
    /// Allume l'écran (initialisation SSD1306) et l'efface.
    void open() noexcept;
    /// Affiche trois lignes (majuscules, chiffres, « / : . - % » et le point médian
    /// UTF-8 « · ») et une barre de progression 0..100 %. N'écrit que si le contenu change.
    void show(const char* title, const char* detail, const char* footer,
              uint8_t progress_pct) noexcept;
    /// Efface et éteint l'écran (0xAE), libère le bus.
    void close() noexcept;
    bool isOpen() const noexcept { return open_; }

private:
    uint32_t last_hash_ = 0U;
    bool open_ = false;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_OLED_H
