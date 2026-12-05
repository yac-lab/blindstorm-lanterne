#ifndef BLINDSTORM_HAL_BOARD_H
#define BLINDSTORM_HAL_BOARD_H

namespace bs::hal {

/// Initialisation carte : Vext maintenu ALLUMÉ (GPIO36 = LOW, jamais coupé) et
/// OLED interne éteinte par commande logicielle 0xAE. Appel unique depuis setup().
void boardInit() noexcept;

} // namespace bs::hal

#endif // BLINDSTORM_HAL_BOARD_H
