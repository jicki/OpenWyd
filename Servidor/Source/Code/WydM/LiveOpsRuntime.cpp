#include "WydM/LiveOpsRuntime.h"

#include "WydM/SeasonConfig.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace wydm {

LiveOpsRuntime& LiveOpsRuntime::Default() {
    static LiveOpsRuntime instance;
    return instance;
}

void LiveOpsRuntime::Reset() {
    configVersion_.store(0, std::memory_order_release);
    expMultiplier_.store(1.0f, std::memory_order_release);
    dropMultiplier_.store(1.0f, std::memory_order_release);
    std::lock_guard<std::mutex> lock(marqueeMu_);
    seenAnnouncements_.clear();
}

float LiveOpsRuntime::ExpMultiplier() const noexcept {
    return expMultiplier_.load(std::memory_order_acquire);
}

float LiveOpsRuntime::DropMultiplier() const noexcept {
    return dropMultiplier_.load(std::memory_order_acquire);
}

int64_t LiveOpsRuntime::ConfigVersion() const noexcept {
    return configVersion_.load(std::memory_order_acquire);
}

float LiveOpsRuntime::ClampMultiplier(float value) noexcept {
    if (!std::isfinite(value) || value < 1.0f) {
        return 1.0f;
    }
    if (value > 5.0f) {
        return 5.0f;
    }
    return value;
}

int64_t LiveOpsRuntime::ScaleExp(int64_t baseExp, float multiplier) noexcept {
    if (baseExp <= 0) {
        return baseExp;
    }
    const float clamped = ClampMultiplier(multiplier);
    if (clamped <= 1.0f) {
        return baseExp;
    }
    const double scaled = static_cast<double>(baseExp) * static_cast<double>(clamped);
    if (!std::isfinite(scaled) || scaled >= static_cast<double>(std::numeric_limits<int64_t>::max())) {
        return std::numeric_limits<int64_t>::max();
    }
    return static_cast<int64_t>(scaled);
}

int LiveOpsRuntime::ScaleDropRate(int baseDropRate, float multiplier) noexcept {
    if (baseDropRate <= 0) {
        return baseDropRate;
    }
    const float clamped = ClampMultiplier(multiplier);
    if (clamped <= 1.0f) {
        return baseDropRate;
    }
    const int scaled = static_cast<int>(static_cast<double>(baseDropRate) / static_cast<double>(clamped));
    return std::max(1, scaled);
}

int64_t LiveOpsRuntime::ScaleExp(int64_t baseExp) const noexcept {
    return ScaleExp(baseExp, ExpMultiplier());
}

int LiveOpsRuntime::ScaleDropRate(int baseDropRate) const noexcept {
    return ScaleDropRate(baseDropRate, DropMultiplier());
}

LiveOpsApplyOutcome LiveOpsRuntime::ApplyRuntimeConfig(const LiveOpsRuntimePayload& payload,
                                                       bool updateGlobalSeasonConfig) {
    LiveOpsApplyOutcome outcome{};

    const float clampedExp = ClampMultiplier(payload.expMultiplier);
    const float clampedDrop = ClampMultiplier(payload.dropMultiplier);
    expMultiplier_.store(clampedExp, std::memory_order_release);
    dropMultiplier_.store(clampedDrop, std::memory_order_release);

    const int64_t prevVer = configVersion_.load(std::memory_order_acquire);
    if (payload.configVersion > 0 && payload.configVersion != prevVer) {
        configVersion_.store(payload.configVersion, std::memory_order_release);
        outcome.versionChanged = true;
    }

    if (updateGlobalSeasonConfig && payload.hasActiveSeason && payload.activeSeason.seasonId > 0) {
        const SeasonConfig& current = ActiveSeasonConfig();
        SeasonConfig merged = current;
        if (merged.ApplySidecarOverlay(payload.activeSeason) && merged.IsValid()) {
            const bool changed = (merged.seasonId != current.seasonId) ||
                                 (merged.name != current.name) ||
                                 (merged.pointsPerTier != current.pointsPerTier) ||
                                 (merged.maxTier != current.maxTier);
            if (changed) {
                outcome.seasonUpdated = true;
                outcome.activeSeasonId = merged.seasonId;
                SetActiveSeasonConfig(std::move(merged));
            } else {
                outcome.activeSeasonId = current.seasonId;
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(marqueeMu_);
        constexpr size_t kMaxSeenAnnouncements = 512;
        for (const auto& ann : payload.marqueeAnnouncements) {
            if (ann.id <= 0) {
                continue;
            }
            const std::string signature = ann.updatedAt + "|" + ann.title + "|" + ann.body;
            auto it = seenAnnouncements_.find(ann.id);
            if (it == seenAnnouncements_.end() || it->second != signature) {
                if (seenAnnouncements_.size() >= kMaxSeenAnnouncements) {
                    seenAnnouncements_.clear();
                }
                seenAnnouncements_[ann.id] = signature;
                outcome.newMarquees.push_back(ann);
            }
        }
    }

    return outcome;
}

bool LiveOpsRuntime::ApplySeasonHotSwapIfChanged(uint32_t& sessionSeasonId,
                                                 SeasonAccountState& state,
                                                 uint32_t activeSeasonId) noexcept {
    if (activeSeasonId == 0) {
        return false;
    }
    if (sessionSeasonId == activeSeasonId && state.seasonId == activeSeasonId) {
        return false;
    }
    SeasonPassEngine engine;
    engine.SwitchSeason(state, activeSeasonId);
    sessionSeasonId = activeSeasonId;
    return true;
}

} // namespace wydm
