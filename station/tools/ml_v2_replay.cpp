// Harnais hôte. Les lectures et les sorties texte restent hors des mesures.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

#include "core/tinyml_classifier.h"

int main() {
    using namespace bs::core;
    using Clock = std::chrono::steady_clock;
    std::vector<RadarReading> corpus;
    unsigned distance, has_gates;
    int count;
    while ((count = std::scanf("%u %u", &distance, &has_gates)) == 2) {
        if (has_gates > 1U || distance > UINT16_MAX) {
            return 1;
        }
        RadarReading reading{};
        reading.distance_cm = static_cast<uint16_t>(distance);
        reading.has_gate_energies = has_gates != 0U;
        for (auto& gate : reading.gate_energies) {
            unsigned value;
            if (std::scanf("%u", &value) != 1 || value > UINT16_MAX) {
                return 1;
            }
            gate = static_cast<uint16_t>(value);
        }
        corpus.push_back(reading);
        const auto result = classifyRadarReading(reading);
        std::printf("%u %u %u\n", static_cast<unsigned>(result.cls),
                    static_cast<unsigned>(result.confidence_pct), static_cast<unsigned>(result.valid));
    }
    if (count != EOF || std::ferror(stdin) || corpus.empty()) {
        return 1;
    }
    std::fflush(stdout);

    constexpr unsigned passes = 128U;
    unsigned checksum = 0U;
    const auto start = Clock::now();
    for (unsigned pass = 0; pass < passes; ++pass) {
        for (const auto& reading : corpus) {
            checksum += classifyRadarReading(reading).confidence_pct;
        }
    }
    const auto elapsed = Clock::now() - start;
    Clock::duration maximum{};
    for (unsigned pass = 0; pass < passes; ++pass) {
        for (const auto& reading : corpus) {
            const auto before = Clock::now();
            const auto result = classifyRadarReading(reading);
            const auto after = Clock::now();
            maximum = std::max(maximum, after - before);
            checksum += result.confidence_pct;
        }
    }
    using Microseconds = std::chrono::duration<double, std::micro>;
    std::fprintf(stderr,
                 "{\"calls_per_measure\":%zu,\"mean_us\":%.9f,\"max_us\":%.6f,\"checksum\":%u}\n",
                 corpus.size() * passes, Microseconds(elapsed).count() / (corpus.size() * passes),
                 Microseconds(maximum).count(), checksum);
    return 0;
}
