#pragma once

#include "WydM/SidecarClient.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>

namespace wydm {

constexpr size_t kMaxSkillPresets = 3;
constexpr size_t kHotbarSlotCount = 16;
constexpr int16_t kEmptySkillSlot = -1;

using HotbarSlots = std::array<int16_t, kHotbarSlotCount>;

enum class PresetError : uint8_t {
    None = 0,
    InvalidPresetIndex = 1,
    UnlearnedSkill = 2,
};

uint8_t EncodeLegacyHotbarByte(int16_t skillId) noexcept;

class LearnedSkillSet {
public:
    void Add(int16_t skillId);
    bool Contains(int16_t skillId) const noexcept;
    static LearnedSkillSet FromMobBitmasks(uint32_t learnedLow, uint32_t learnedHigh, int cls);

private:
    std::unordered_set<int16_t> skills_;
};

class SkillPresetManager {
public:
    SkillPresetManager();

    PresetError SavePreset(uint8_t presetIdx,
                           const HotbarSlots& slots,
                           const LearnedSkillSet& learned,
                           std::string name = "");

    void LoadHydratedPreset(uint8_t presetIdx,
                            const HotbarSlots& slots,
                            std::string name,
                            bool isActive);

    PresetError SwitchPreset(uint8_t presetIdx, HotbarSlots& activeHotbar) noexcept;
    PresetError SwitchPreset(uint8_t presetIdx, const LearnedSkillSet& learned, HotbarSlots& activeHotbar) noexcept;

    uint8_t ActivePresetIndex() const noexcept { return activePreset_; }
    const HotbarSlots& GetPresetSlots(uint8_t presetIdx) const;
    SkillPresetSyncPayload BuildSyncPayload(uint8_t presetIdx) const;

private:
    std::array<HotbarSlots, kMaxSkillPresets> presets_;
    std::array<std::string, kMaxSkillPresets> names_;
    uint8_t activePreset_ = 0;
};

} // namespace wydm
