const DEFAULT_PRESETS = [
  { name: "P1", slots: [1, 2, 3, 4, 5, 6], transcendenceSkillId: 304 },
  { name: "P2", slots: [7, 8, 9, 10, 11, 12], transcendenceSkillId: 304 },
  { name: "P3", slots: [13, 14, 15, 16, 17, 18], transcendenceSkillId: 304 },
];

export function createSkillWheelController({
  presets = DEFAULT_PRESETS,
  now = () => Date.now(),
  onCast = null,
  onPresetSwitch = null,
  onPotion = null,
  onTargetLock = null,
} = {}) {
  const normalizedPresets = presets.slice(0, 3).map((p, idx) => ({
    name: p?.name || `P${idx + 1}`,
    slots: Array.isArray(p?.slots) ? p.slots.slice(0, 6) : [1, 2, 3, 4, 5, 6],
    transcendenceSkillId: Number.isInteger(p?.transcendenceSkillId)
      ? p.transcendenceSkillId
      : 304,
  }));

  let activePresetIdx = 0;
  // Cooldown map keyed by skillId persists across preset switches (Phase 04 invariant).
  const cooldownReadyAt = new Map();

  function isOnCooldown(skillId) {
    const readyAt = cooldownReadyAt.get(skillId) || 0;
    return now() < readyAt;
  }

  function remainingCooldownMs(skillId) {
    const readyAt = cooldownReadyAt.get(skillId) || 0;
    return Math.max(0, readyAt - now());
  }

  function getActivePresetIndex() {
    return activePresetIdx;
  }

  function getActivePreset() {
    return normalizedPresets[activePresetIdx];
  }

  function getActiveSlots() {
    return [...normalizedPresets[activePresetIdx].slots];
  }

  function switchPreset(nextIdx) {
    if (
      !Number.isInteger(nextIdx) ||
      nextIdx < 0 ||
      nextIdx >= normalizedPresets.length
    ) {
      return false;
    }
    if (nextIdx === activePresetIdx) {
      return true;
    }
    activePresetIdx = nextIdx;
    if (typeof onPresetSwitch === "function") {
      onPresetSwitch(activePresetIdx, getActivePreset());
    }
    return true;
  }

  function triggerSlot(slotIndex, cooldownMs = 1500) {
    const preset = getActivePreset();
    if (!Number.isInteger(slotIndex) || slotIndex < 0 || slotIndex >= preset.slots.length) {
      return false;
    }
    const skillId = preset.slots[slotIndex];
    if (isOnCooldown(skillId)) {
      return false;
    }
    if (cooldownMs > 0) {
      cooldownReadyAt.set(skillId, now() + cooldownMs);
    }
    if (typeof onCast === "function") {
      onCast({
        presetIndex: activePresetIdx,
        slotIndex,
        skillId,
        isTranscendence: false,
      });
    }
    return true;
  }

  function triggerTranscendence(cooldownMs = 11000) {
    const preset = getActivePreset();
    const skillId = preset.transcendenceSkillId;
    if (isOnCooldown(skillId)) {
      return false;
    }
    if (cooldownMs > 0) {
      cooldownReadyAt.set(skillId, now() + cooldownMs);
    }
    if (typeof onCast === "function") {
      onCast({
        presetIndex: activePresetIdx,
        slotIndex: -1,
        skillId,
        isTranscendence: true,
      });
    }
    return true;
  }

  function triggerPotion(potionType) {
    if (typeof onPotion === "function") {
      onPotion(potionType);
    }
    return true;
  }

  function triggerTargetLock() {
    if (typeof onTargetLock === "function") {
      onTargetLock();
    }
    return true;
  }

  return {
    getActivePresetIndex,
    getActivePreset,
    getActiveSlots,
    isOnCooldown,
    remainingCooldownMs,
    switchPreset,
    triggerSlot,
    triggerTranscendence,
    triggerPotion,
    triggerTargetLock,
  };
}
