#include "test_harness.h"

int run_config_tests() noexcept;
int run_ld2420_parser_tests() noexcept;
int run_alert_frame_tests() noexcept;

int main() {
    int failures = 0;
    failures += run_config_tests();
    failures += run_ld2420_parser_tests();
    failures += run_alert_frame_tests();
    return (failures == 0) ? 0 : 1;
}
