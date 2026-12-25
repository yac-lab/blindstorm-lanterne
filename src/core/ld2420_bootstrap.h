#ifndef BLINDSTORM_CORE_LD2420_BOOTSTRAP_H
#define BLINDSTORM_CORE_LD2420_BOOTSTRAP_H

#include <stddef.h>
#include <stdint.h>

#include "core/ld2420_parser.h"

namespace bs::core {

// ============================================================================
// Initialisation bornée et surveillance du HLK-LD2420 — machine à états pure (zéro HAL,
// zéro heap).
//
// Séquence : activer la configuration (0x00FF) -> mode énergie 0x04 (0x0012)
// -> quitter la configuration (0x00FE) -> attendre une trame énergie de 45 octets.
// Chaque commande attend son ACK (commande | 0x0100, statut 0) avec un nombre
// borné de tentatives. Au premier échec (silence au démarrage compris), nous
// envoyons CMD_RESTART (0x0068) puis rejouons la séquence une seule fois ;
// un second échec bascule explicitement en mode dégradé (aucun blocage).
//
// Surveillance : le LD2420 oublie le mode énergie à chaque redémarrage. Après une
// microcoupure, il revient en mode texte d'usine sans rien signaler. Une seule preuve fait
// donc foi, la trame de 45 octets : sans elle pendant energy_frame_timeout_ms (elle arrive
// toutes les 110 ms, 137 ms au pire sur nos captures), la séquence est relancée. En mode
// dégradé, un nouvel essai a lieu toutes les retry_delay_ms.
// ============================================================================

enum class RadarLink : uint8_t {
    Booting = 0,  // séquence d'init en cours : lectures non votantes
    Ready = 1,    // mode énergie confirmé (trames de 45 octets reçues)
    Degraded = 2, // init échouée : lectures disponibles (ASCII / état), au plus un indice
};

inline constexpr uint16_t kLd2420CmdEnableConfig = 0x00FFU;
inline constexpr uint16_t kLd2420CmdDisableConfig = 0x00FEU;
inline constexpr uint16_t kLd2420CmdWriteSysParam = 0x0012U;
inline constexpr uint16_t kLd2420CmdRestart = 0x0068U;
inline constexpr uint16_t kLd2420AckFlag = 0x0100U;
inline constexpr uint16_t kLd2420ProtocolVersion = 0x0002U;
inline constexpr uint16_t kLd2420ParamSystemMode = 0x0000U;
inline constexpr uint16_t kLd2420SystemModeEnergy = 0x0004U;
inline constexpr size_t kLd2420CmdMaxBytes = 24U;

/// Encode une commande LD2420 : FD FC FB FA | len LE | cmd LE | data | 04 03 02 01.
/// Retourne la taille écrite, 0 si `out` est trop petit ou `data` invalide.
size_t buildLd2420Command(uint16_t command, const uint8_t* data, size_t data_len, uint8_t* out,
                          size_t cap) noexcept;

struct Ld2420BootstrapConfig {
    uint32_t ack_timeout_ms = 300U;          // attente d'un ACK
    uint8_t max_attempts = 3U;               // tentatives par commande
    uint32_t energy_frame_timeout_ms = 2000U; // silence toléré entre deux trames de 45 octets
    uint32_t restart_settle_ms = 2500U;      // redémarrage du radar après CMD_RESTART
    uint32_t retry_delay_ms = 5000U;         // mode dégradé : pause entre deux essais
    uint32_t pause_ms = 250U;                // durée comptée au plus entre deux step()
};

class Ld2420Bootstrap {
public:
    explicit Ld2420Bootstrap(const Ld2420BootstrapConfig& config = Ld2420BootstrapConfig{}) noexcept;

    void start(uint32_t now_ms) noexcept;
    /// Avance la séquence, puis surveille le mode énergie. À appeler à chaque tour où l'UART
    /// du radar est lu : une interruption (balayage RF, radar masqué) ne compte pas comme un
    /// silence du radar. Si une commande doit partir, l'écrit dans `out` et retourne sa
    /// taille (à transmettre telle quelle sur l'UART), sinon 0.
    size_t step(uint32_t now_ms, const Ld2420Parser& parser, uint8_t* out, size_t cap) noexcept;

    RadarLink link() const noexcept { return link_; }
    bool restartSent() const noexcept { return restarted_; }
    /// Séquences relancées depuis start() (diagnostic).
    uint32_t relaunches() const noexcept { return relaunches_; }

private:
    enum class Phase : uint8_t { EnableConfig, SetMode, DisableConfig, WaitEnergy, Restarting, Done };

    size_t sendPhaseCommand(uint32_t now_ms, const Ld2420Parser& parser, uint8_t* out,
                            size_t cap) noexcept;
    size_t fail(uint32_t now_ms, uint8_t* out, size_t cap) noexcept;
    void enterPhase(Phase phase) noexcept;
    void noteEnergyFrame(uint32_t now_ms, uint32_t energy_frames) noexcept;

    Ld2420BootstrapConfig cfg_;
    uint32_t deadline_ms_ = 0U;
    uint32_t last_step_ms_ = 0U;
    uint32_t relaunches_ = 0U;
    uint32_t ack_base_ = 0U;
    uint32_t energy_base_ = 0U;
    Phase phase_ = Phase::Done;
    RadarLink link_ = RadarLink::Booting;
    uint8_t attempts_ = 0U;
    bool waiting_ = false;
    bool restarted_ = false;
};

} // namespace bs::core

#endif // BLINDSTORM_CORE_LD2420_BOOTSTRAP_H
