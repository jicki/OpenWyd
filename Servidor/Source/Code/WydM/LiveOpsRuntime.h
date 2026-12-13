#pragma once

#include "WydM/SeasonPass.h"
#include "WydM/SidecarClient.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace wydm {

struct LiveOpsApplyOutcome {
    bool versionChanged = false;
    bool seasonUpdated = false;
    uint32_t activeSeasonId = 0;
    std::vector<LiveOpsAnnouncementPayload> newMarquees;
};

class LiveOpsRuntime {
public:
    LiveOpsRuntime() = default;

    static LiveOpsRuntime& Default();

    void Reset();

    float ExpMultiplier() const noexcept;
    float DropMultiplier() const noexcept;
    int64_t ConfigVersion() const noexcept;

    static float ClampMultiplier(float value) noexcept;
    static int64_t ScaleExp(int64_t baseExp, float multiplier) noexcept;
    static int ScaleDropRate(int baseDropRate, float multiplier) noexcept;

    int64_t ScaleExp(int64_t baseExp) const noexcept;
    int ScaleDropRate(int baseDropRate) const noexcept;

    LiveOpsApplyOutcome ApplyRuntimeConfig(const LiveOpsRuntimePayload& payload,
                                           bool updateGlobalSeasonConfig = true);

    static bool ApplySeasonHotSwapIfChanged(uint32_t& sessionSeasonId,
                                            SeasonAccountState& state,
                                            uint32_t activeSeasonId) noexcept;

private:
    std::atomic<int64_t> configVersion_{0};
    std::atomic<float> expMultiplier_{1.0f};
    std::atomic<float> dropMultiplier_{1.0f};

    std::mutex marqueeMu_;
    std::unordered_map<int64_t, std::string> seenAnnouncements_;
};

} // namespace wydm
