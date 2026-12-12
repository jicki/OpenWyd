#include "WydM/SkillPresets.h"

#include "WydM/ClassSystem.h"
#include "WydM/TranscendenceSkills.h"

namespace wydm {

uint8_t EncodeLegacyHotbarByte(int16_t skillId) noexcept {
    if (skillId < 0 || skillId > 254) {
        return 255u;
    }
    return static_cast<uint8_t>(skillId);
}

void LearnedSkillSet::Add(int16_t skillId) {
    if (skillId >= 0) {
        skills_.insert(skillId);
    }
}

bool LearnedSkillSet::Contains(int16_t skillId) const noexcept {
    return skills_.find(skillId) != skills_.end();
}

LearnedSkillSet LearnedSkillSet::FromMobBitmasks(uint32_t learnedLow, uint32_t learnedHigh, int cls) {
    LearnedSkillSet set;
    if (!IsValidClass(cls)) {
        return set;
    }
    const int baseSkill = ClassBaseSkillStart(cls);
    if (baseSkill < 0) {
        return set;
    }
    for (int bit = 0; bit < 24; ++bit) {
        if ((learnedLow & (1u << bit)) != 0u) {
            set.Add(static_cast<int16_t>(baseSkill + bit));
        }
    }
    for (int16_t skillId = 300; skillId < 308; ++skillId) {
        const uint32_t mask = TranscendenceSkillBitMask(skillId);
        if (mask == 0u || (learnedHigh & mask) == 0u) {
            continue;
        }
        const TranscendenceSkillDef* def = FindTranscendenceSkill(skillId);
        if (def != nullptr && def->ownerClass == static_cast<CharacterClass>(cls)) {
            set.Add(skillId);
        }
    }
    return set;
}

SkillPresetManager::SkillPresetManager() {
    for (size_t i = 0; i < kMaxSkillPresets; ++i) {
        presets_[i].fill(kEmptySkillSlot);
        names_[i] = "Preset " + std::to_string(i + 1);
    }
}

PresetError SkillPresetManager::SavePreset(uint8_t presetIdx,
                                           const HotbarSlots& slots,
                                           const LearnedSkillSet& learned,
                                           std::string name) {
    if (presetIdx >= kMaxSkillPresets) {
        return PresetError::InvalidPresetIndex;
    }
    for (int16_t skillId : slots) {
        if (skillId == kEmptySkillSlot) {
            continue;
        }
        if (skillId < 0 || !learned.Contains(skillId)) {
            return PresetError::UnlearnedSkill;
        }
    }
    presets_[presetIdx] = slots;
    if (!name.empty()) {
        names_[presetIdx] = std::move(name);
    }
    return PresetError::None;
}

void SkillPresetManager::LoadHydratedPreset(uint8_t presetIdx,
                                            const HotbarSlots& slots,
                                            std::string name,
                                            bool isActive) {
    if (presetIdx >= kMaxSkillPresets) {
        return;
    }
    presets_[presetIdx] = slots;
    if (!name.empty()) {
        names_[presetIdx] = std::move(name);
    }
    if (isActive) {
        activePreset_ = presetIdx;
    }
}

PresetError SkillPresetManager::SwitchPreset(uint8_t presetIdx, HotbarSlots& activeHotbar) noexcept {
    if (presetIdx >= kMaxSkillPresets) {
        return PresetError::InvalidPresetIndex;
    }
    activePreset_ = presetIdx;
    activeHotbar = presets_[presetIdx];
    return PresetError::None;
}

PresetError SkillPresetManager::SwitchPreset(uint8_t presetIdx,
                                             const LearnedSkillSet& learned,
                                             HotbarSlots& activeHotbar) noexcept {
    if (presetIdx >= kMaxSkillPresets) {
        return PresetError::InvalidPresetIndex;
    }
    for (int16_t skillId : presets_[presetIdx]) {
        if (skillId != kEmptySkillSlot && !learned.Contains(skillId)) {
            return PresetError::UnlearnedSkill;
        }
    }
    activePreset_ = presetIdx;
    activeHotbar = presets_[presetIdx];
    return PresetError::None;
}

const HotbarSlots& SkillPresetManager::GetPresetSlots(uint8_t presetIdx) const {
    return presets_[presetIdx < kMaxSkillPresets ? presetIdx : 0];
}

SkillPresetSyncPayload SkillPresetManager::BuildSyncPayload(uint8_t presetIdx) const {
    const uint8_t idx = presetIdx < kMaxSkillPresets ? presetIdx : 0;
    SkillPresetSyncPayload payload{};
    payload.presetIndex = static_cast<int16_t>(idx);
    payload.name = names_[idx];
    payload.isActive = (idx == activePreset_);
    payload.hotbarSlots.reserve(kHotbarSlotCount);
    for (int16_t slot : presets_[idx]) {
        payload.hotbarSlots.push_back(static_cast<int32_t>(slot));
    }
    return payload;
}

} // namespace wydm
