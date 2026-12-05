#include <type_traits>

#include "config.h"
#include "core/hal_status.h"
#include "test_harness.h"

static_assert((BS_NODE_ROLE == BS_ROLE_PROBE) || (BS_NODE_ROLE == BS_ROLE_GATEWAY),
              "Invalid BS_NODE_ROLE");
static_assert(BS_FEAT_OLED == 0, "OLED must be disabled via 0xAE by default");
static_assert(BS_FEAT_TOF_VL53L1X == 0, "VL53L1X must be disabled by default");
static_assert(BS_FEAT_OPAMP_LMC6482 == 0, "LMC6482AIN must be disabled by default");
static_assert(BS_VEXT_CUT_ALLOWED == 0, "Vext cut must be disabled by default");
static_assert(BS_FEAT_LORA_SX1262 == 1, "SX1262 LoRa must be enabled on both roles");

#if BS_NODE_ROLE == BS_ROLE_PROBE
static_assert(BS_FEAT_RADAR_LD2420 == 1, "Probe must enable LD2420 radar");
static_assert(BS_FEAT_IMU_MPU6050 == 1, "Probe must enable MPU-6050 IMU");
static_assert(BS_FEAT_PIEZO_ADC == 1, "Probe must enable piezo ADC");
static_assert(BS_FEAT_VBAT_ADC == 0, "Probe uses USB-OTG power (VBAT ADC disabled)");
static_assert(BS_FEAT_WIFI_SOFTAP_UDP == 0, "Wi-Fi SoftAP UDP must be disabled");
static_assert(BS_FEAT_RF_PASSIVE_SCAN == 1, "Probe must enable on-demand BLE passive RF scan");
#elif BS_NODE_ROLE == BS_ROLE_GATEWAY
static_assert(BS_FEAT_RADAR_LD2420 == 0, "Gateway must disable LD2420 radar");
static_assert(BS_FEAT_IMU_MPU6050 == 0, "Gateway must disable MPU-6050 IMU");
static_assert(BS_FEAT_PIEZO_ADC == 0, "Gateway must disable piezo ADC");
static_assert(BS_FEAT_VBAT_ADC == 0, "Gateway must disable VBAT ADC");
static_assert(BS_FEAT_WIFI_SOFTAP_UDP == 0, "Gateway must disable Wi-Fi SoftAP UDP");
static_assert(BS_FEAT_RF_PASSIVE_SCAN == 0, "Gateway must disable passive RF scan");
#endif

static_assert(bs::hw::kPinUnassigned == -1, "Unassigned sentinel must be -1");
static_assert(!bs::hw::isPinAssigned(bs::hw::kPinUnassigned), "Unassigned sentinel must fail isPinAssigned");
static_assert(!bs::hw::isPinAssigned(bs::hw::kPinMpuInt), "MPU INT must be unassigned by default");
static_assert(!bs::hw::isPinAssigned(bs::hw::kPinTofInt), "ToF INT must be unassigned by default");
static_assert(bs::hw::isPinAssigned(bs::hw::kPinPiezoAdc), "Piezo ADC pin must be assigned");
static_assert(bs::hw::isPinAssigned(bs::hw::kPinVextCtrl), "Vext control pin must be assigned");
static_assert(bs::hw::kPinVextCtrl == 36, "Vext control must use GPIO36 (confirmed active LOW on V4.3 #2)");
static_assert(bs::hw::kVextActiveLow == true, "Vext must be active LOW");
static_assert(bs::hw::kOledI2cAddr == 0x3CU, "OLED I2C address must be 0x3C");
static_assert((bs::hw::kOledVextSettleMs >= 80U) && (bs::hw::kOledVextSettleMs <= 100U),
              "OLED Vext settle delay must be 80-100 ms before first 0x3C ping");
static_assert(bs::hw::kPinPiezoAdc == 4, "Piezo ADC must use GPIO4");
static_assert(bs::hw::kPinPiezoAdc != bs::hw::kPinPaCtx, "Piezo ADC must not collide with PA CTX (GPIO5)");
static_assert(bs::hw::kLoraMaxPayloadBytes <= 32U, "LoRa payload must be <= 32 bytes");
static_assert((bs::hw::kPiezoWindowSamples & (bs::hw::kPiezoWindowSamples - 1U)) == 0U,
              "kPiezoWindowSamples must be a power of 2");

static_assert(bs::hw::kRadarSignalTimeoutMs == 3000U, "Radar signal timeout must be 3000 ms");
static_assert(bs::hw::kRadarMaxRangeCm == 1200U, "Radar max range must be 1200 cm");

static_assert(std::is_same_v<std::underlying_type_t<bs::HalStatus>, uint8_t>,
              "HalStatus must be backed by uint8_t");
static_assert(static_cast<uint8_t>(bs::HalStatus::OK) == 0U, "HalStatus::OK must equal 0");
static_assert(bs::HalStatus::OK != bs::HalStatus::TIMEOUT, "HalStatus values must be distinct");
static_assert(bs::HalStatus::OK != bs::HalStatus::BUS_ERR, "HalStatus values must be distinct");
static_assert(bs::HalStatus::OK != bs::HalStatus::DISABLED, "HalStatus values must be distinct");
static_assert(bs::HalStatus::TIMEOUT != bs::HalStatus::BUS_ERR, "HalStatus values must be distinct");
static_assert(bs::HalStatus::TIMEOUT != bs::HalStatus::DISABLED, "HalStatus values must be distinct");
static_assert(bs::HalStatus::BUS_ERR != bs::HalStatus::DISABLED, "HalStatus values must be distinct");

namespace {

void test_config_pin_helper_runtime(bs::test::SuiteContext& ctx) {
    const int8_t unassigned = bs::hw::kPinUnassigned;
    const int8_t radar_rx = bs::hw::kPinRadarRx;
    BS_TEST_CHECK(ctx, !bs::hw::isPinAssigned(unassigned));
    BS_TEST_CHECK(ctx, bs::hw::isPinAssigned(radar_rx));
}

} // namespace

int run_config_tests() noexcept {
    bs::test::SuiteContext ctx{};
    bs::test::runTestCase(ctx, "config_and_hal_status_static_contract", test_config_pin_helper_runtime);
    return ctx.failures;
}
