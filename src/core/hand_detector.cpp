#include "core/hand_detector.h"

#include <stddef.h>

namespace bs::core {

namespace {

constexpr uint8_t kBlockSamples = 5U; // 50 ms à kImuPollHz
constexpr int64_t kLsbPerDps = 131;   // MPU-6050 à ±250 °/s

// Seuil au carré, à l'échelle de l'écart entre deux sommes de kBlockSamples échantillons.
constexpr int64_t squaredLimit(uint16_t mdps) noexcept {
    const int64_t lsb = (static_cast<int64_t>(mdps) * kLsbPerDps * kBlockSamples) / 1000;
    return lsb * lsb;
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

bool HandDetector::feed(int16_t gx, int16_t gy, int16_t gz, uint32_t now_ms) noexcept {
    sum_[0] += gx;
    sum_[1] += gy;
    sum_[2] += gz;
    if (++samples_ < kBlockSamples) {
        return false;
    }
    samples_ = 0U;
    int64_t rotation_sq = 0;
    for (size_t i = 0U; i < 3U; ++i) {
        const int64_t d = static_cast<int64_t>(sum_[i]) - static_cast<int64_t>(prev_sum_[i]);
        rotation_sq += d * d;
        prev_sum_[i] = sum_[i];
        sum_[i] = 0;
    }
    if (!has_prev_) {
        has_prev_ = true; // premier bloc : rien à quoi le comparer
        return false;
    }
    vote(rotation_sq, now_ms);
    return true;
}

void HandDetector::vote(int64_t rotation_sq, uint32_t now_ms) noexcept {
    if (rotation_sq <= squaredLimit(cfg_.calm_mdps)) {
        if (calm_blocks_ < 255U) {
            ++calm_blocks_;
        }
        if (votes_ > 0U) {
            --votes_;
        }
        if (votes_ == 0U) {
            in_hand_ = false;
        }
        return;
    }
    calm_blocks_ = 0U;
    const bool firm = rotation_sq > squaredLimit(cfg_.firm_mdps);
    if (front_seen_ && (now_ms - front_ms_) <= (firm ? cfg_.impact_ms : cfg_.ring_ms)) {
        return; // vibration d'un coup
    }
    const uint8_t added = firm ? cfg_.firm_votes : 1U;
    votes_ = (votes_ + added > cfg_.max_votes) ? cfg_.max_votes
                                               : static_cast<uint8_t>(votes_ + added);
    if (votes_ >= cfg_.hold_votes) {
        in_hand_ = true;
    }
}

void HandDetector::notePiezoFront(uint32_t now_ms) noexcept {
    if (front_seen_ && (now_ms - front_ms_) < cfg_.impact_ms) {
        return;
    }
    front_seen_ = true;
    front_ms_ = now_ms;
    calm_blocks_ = 0U;
}

} // namespace bs::core
