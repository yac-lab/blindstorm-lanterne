#include "test_harness.h"

int run_config_tests() noexcept;
int run_ld2420_parser_tests() noexcept;
int run_alert_frame_tests() noexcept;
int run_tinyml_classifier_tests() noexcept;
int run_hand_detector_tests() noexcept;
int run_probe_engine_tests() noexcept;
int run_robustness_tests() noexcept;
int run_tactical_msg_tests() noexcept;
int run_lora_arbiter_tests() noexcept;
int run_rf_scan_tests() noexcept;
int run_contract_tests() noexcept;

int main() {
    int failures = 0;
    failures += run_config_tests();
    failures += run_ld2420_parser_tests();
    failures += run_alert_frame_tests();
    failures += run_tinyml_classifier_tests();
    failures += run_hand_detector_tests();
    failures += run_probe_engine_tests();
    failures += run_robustness_tests();
    failures += run_tactical_msg_tests();
    failures += run_lora_arbiter_tests();
    failures += run_rf_scan_tests();
    failures += run_contract_tests();
    return (failures == 0) ? 0 : 1;
}
