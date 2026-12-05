# Inventaire Matériel — BlindStorm (Équipe Lanterne)

Récapitulatif consolidé des composants physiques validés pour le hackathon Ayiti AI 2026 (`LoRa 915 MHz @ 14 dBm` + `HLK-LD2420` + `MPU-6050` + `Piézo 35 mm` validés en coexistence).

> Pour les règles de sécurité électrique et RF, suivre [pinmap.md](pinmap.md).

## Tableau récapitulatif des composants actifs

| Composant | Fiche technique | Statut | Alimentation (`VCC`) | Interfaces / Bus | Points critiques principaux |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Heltec WiFi LoRa 32 V4** (`HTIT-WB32LAF V4.3`, Unité #1 — **Sonde**) | [heltec-wifi-lora-32-v4.md](components/heltec-wifi-lora-32-v4.md) | Validée `USB-C`/RF & coexistence 3 capteurs | `USB-OTG` (`Motorola Moto G Pure`), `Vext` = `GPIO36` (actif `LOW` permanent) | `ESP32-S3R2` (`16 MB` Flash, `2 MB` PSRAM), `SX1262` + `KCT8103L` (`915 MHz`), `BLE 5` | OLED éteint par `0xAE` avec `GPIO36 = LOW` maintenu (`BS_VEXT_CUT_ALLOWED = 0`) ; antenne `915 MHz` obligatoire |
| **Heltec WiFi LoRa 32 V4** (`HTIT-WB32LAF V4.3`, Unité #2 — **Passerelle**) | [heltec-wifi-lora-32-v4-2.md](components/heltec-wifi-lora-32-v4-2.md) | Validée `USB-C`/RF | `USB Type-C` vers PC **Station** | `ESP32-S3R2`, `SX1262` + `KCT8103L` (`915 MHz`) | Aucun câblage externe requis ; antenne `915 MHz` vissée en permanence |
| **Radar 24 GHz `HLK-LD2420`** (`V2.1`) | [hlk-ld2420-radar-24ghz.md](components/hlk-ld2420-radar-24ghz.md) | Validé sur **Sonde** | **`3.0V–3.6V`** (nominal `3.3V`) — **max `3.6V` strict** | `UART1` (`GPIO41/42`) + `OT2` (`GPIO38`) | **Ne jamais alimenter en `5V`** ; pas connecteur `J2` `1.27 mm` |
| **MPU-6050 / GY-521** (IMU 6 DOF) | [mpu6050-gy521.md](components/mpu6050-gy521.md) | Validé sur **Sonde** | `3V3` régulé | `Wire1` (`GPIO47/48`, `400 kHz`, `0x68`) | Garde-fou mouvement opérateur (`STABILISER_SONDE`) |
| **Disques piézoélectriques 35 mm (`uxcell`)** | [piezo-disc-35mm.md](components/piezo-disc-35mm.md) | Validé sur **Sonde** | Passif | `ADC1_CH3` (`GPIO4`) | Pont passif `1 MΩ` + polarisation `100 kΩ/100 kΩ` + clamp `1N4148` + `10 kΩ` série |
| **Diode `1N4148` (`DO-35`)** | [diode-1n4148-do35.md](components/diode-1n4148-do35.md) | En main | Passif (`200 mA`, `100 V` max) | Discret axial | Protection obligatoire de l'entrée `GPIO4` |
| **Kit résistances DEYUE `dy1802`** (`0 Ω–1 MΩ`) | [resistor-kit-deyue-605pcs.md](components/resistor-kit-deyue-605pcs.md) | En main | Passif (`1/4 W`) | Discret axial | Décharge `1 MΩ`, pont `100 kΩ`, série `10 kΩ` |
| **Câble pigtail `U.FL` / `IPEX` → `SMA` (`10 cm`)** | [pigtail-ufl-sma-female-10cm.md](components/pigtail-ufl-sma-female-10cm.md) | En main | Passif RF (`50 Ω`) | Coaxial `IPEX` ↔ `SMA` | Relie le port `IPEX` supérieur LoRa à l'antenne `915 MHz` |
| **Antennes LoRa `915 MHz` `SMA` (`Slinkdsco`)** | [antenna-lora-915mhz-sma.md](components/antenna-lora-915mhz-sma.md) | En main | Passif RF (`915 MHz`, `50 Ω`) | Coaxial `SMA` | Toujours branchées avant mise sous tension |

---

## Éléments hors périmètre hackathon (Roadmap v2)
- Capteur ToF optique, étage d'amplification analogique active et batterie `LiPo 3000 mAh` dédiée en boîtier IP65 : exclus du périmètre v1 (flags désactivés à `0` dans `src/config.h`) ; alimentation assurée en `USB-OTG` (`Motorola Moto G Pure`) et USB-C.
