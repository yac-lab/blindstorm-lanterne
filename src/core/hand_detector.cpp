#include "core/hand_detector.h"

#include <stddef.h>

namespace bs::core {

namespace {

constexpr uint8_t kBlockSamples = 5U; // 50 ms à kImuPollHz
constexpr int64_t kLsbPerDps = 131;   // MPU-6050 à ±250 °/s
constexpr int32_t kRestBlocks = 4;    // le repère du repos suit les blocs calmes
constexpr int32_t kAngleBlocks = 32;  // l'angle s'oublie en ~1,6 s : à chaque coup fort, la
                                      // Sonde pivote un peu sur place (0,3° au plus)

constexpr int64_t square(int64_t v) noexcept { return v * v; }

// Limites au carré : écart entre deux sommes de bloc, puis angle en LSB x échantillons.
constexpr int64_t changeLimit(uint16_t mdps) noexcept {
    return square((static_cast<int64_t>(mdps) * kLsbPerDps * kBlockSamples) / 1000);
}
constexpr int64_t angleLimit(uint16_t mdeg) noexcept {
    return square((static_cast<int64_t>(mdeg) * kLsbPerDps * bs::hw::kImuPollHz) / 1000);
}

} // namespace

ImuFreezeWatch::Verdict ImuFreezeWatch::check(const int16_t (&raw)[6]) noexcept {
    bool same = true;
    for (size_t i = 0U; i < 6U; ++i) {
        same = same && raw[i] == prev_[i];
        prev_[i] = raw[i];
    }
    if (!has_prev_) {
        has_prev_ = true;
        return Verdict::Repeated;
    }
    if (!same) {
        repeats_ = 0U;
        return Verdict::Live;
    }
    if (++repeats_ < kFrozenSamples) {
        return Verdict::Repeated;
    }
    reset();
    return Verdict::Frozen;
}

HandDetector::HandDetector(const HandDetectorConfig& config) noexcept
    : cfg_(config), votes_(config.start_votes) {}

void HandDetector::reset() noexcept {
    *this = HandDetector(cfg_);
}

bool HandDetector::feed(int16_t gx, int16_t gy, int16_t gz) noexcept {
    sum_[0] += gx;
    sum_[1] += gy;
    sum_[2] += gz;
    if (++samples_ < kBlockSamples) {
        return false;
    }
    samples_ = 0U;
    const bool judged = has_prev_; // premier bloc : rien à quoi le comparer
    if (judged) {
        int64_t change_sq = 0;
        for (size_t i = 0U; i < 3U; ++i) {
            change_sq += square(static_cast<int64_t>(sum_[i]) - prev_sum_[i]);
        }
        const bool calm = change_sq <= changeLimit(cfg_.calm_mdps);
        if (in_hand_) {
            voteCalm(calm);
        } else {
            trackAngle();
        }
        for (size_t i = 0U; calm && i < 3U; ++i) {
            rest_[i] += (sum_[i] - rest_[i]) / kRestBlocks;
        }
    }
    for (size_t i = 0U; i < 3U; ++i) {
        if (!judged) {
            rest_[i] = sum_[i];
        }
        prev_sum_[i] = sum_[i];
        sum_[i] = 0;
    }
    has_prev_ = true;
    return judged;
}

void HandDetector::voteCalm(bool calm) noexcept {
    if (!calm) {
        votes_ = (votes_ < cfg_.max_votes) ? static_cast<uint8_t>(votes_ + 1U) : cfg_.max_votes;
        return;
    }
    if (votes_ > 0U) {
        --votes_;
    }
    if (votes_ == 0U) {
        in_hand_ = false;
        doubtful_ = false;
        for (int32_t& axis : turned_) {
            axis = 0;
        }
    }
}

void HandDetector::trackAngle() noexcept {
    int64_t angle_sq = 0;
    for (size_t i = 0U; i < 3U; ++i) {
        turned_[i] += (sum_[i] - rest_[i]) - turned_[i] / kAngleBlocks;
        angle_sq += square(turned_[i]);
    }
    doubtful_ = angle_sq > angleLimit(cfg_.lift_mdeg / 2U);
    if (angle_sq > angleLimit(cfg_.lift_mdeg)) {
        in_hand_ = true;
        votes_ = cfg_.max_votes;
    }
}

} // namespace bs::core
