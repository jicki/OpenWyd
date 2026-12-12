const WM_KEYDOWN = 0x0100;
const WM_KEYUP = 0x0101;

const DIR_KEYS = {
  up: 0x57,    // W
  down: 0x53,  // S
  left: 0x41,  // A
  right: 0x44, // D
};

export function createWasmInputBridge(getModule = () => globalThis.Module) {
  const heldDirKeys = new Set();

  function sendKey(msg, vk) {
    const M = getModule();
    if (!M) return;
    if (typeof M._wyd_key_event === "function") {
      M._wyd_key_event(msg, vk >>> 0, 0);
    } else if (typeof M._wyd_dinput_key_event === "function") {
      M._wyd_dinput_key_event(msg, vk >>> 0);
    }
  }

  function syncDirectionKey(keyName, pressed) {
    const vk = DIR_KEYS[keyName];
    const wasPressed = heldDirKeys.has(vk);
    if (pressed && !wasPressed) {
      heldDirKeys.add(vk);
      sendKey(WM_KEYDOWN, vk);
    } else if (!pressed && wasPressed) {
      heldDirKeys.delete(vk);
      sendKey(WM_KEYUP, vk);
    }
  }

  function applyJoystickVector({ dx, dy, magnitude }) {
    const active = magnitude > 0;
    syncDirectionKey("left", active && dx < -0.35);
    syncDirectionKey("right", active && dx > 0.35);
    syncDirectionKey("up", active && dy < -0.35);
    syncDirectionKey("down", active && dy > 0.35);
  }

  function pulseKey(vk) {
    sendKey(WM_KEYDOWN, vk);
    setTimeout(() => sendKey(WM_KEYUP, vk), 40);
  }

  function triggerSkillSlot(slotIndex) {
    const vk = 0x31 + (slotIndex % 6); // '1'..'6'
    pulseKey(vk);
  }

  function triggerTranscendenceSkill() {
    pulseKey(0x54); // 'T'
  }

  function triggerPotion(kind) {
    pulseKey(kind === "mp" ? 0x45 : 0x51); // 'E' (MP) / 'Q' (HP)
  }

  function triggerTargetLock() {
    pulseKey(0x09); // Tab
  }

  function switchSkillPreset(presetIdx) {
    if (!Number.isInteger(presetIdx) || presetIdx < 0 || presetIdx >= 3) {
      return false;
    }
    const M = getModule();
    if (!M || typeof M._wyd_send_skill_preset_sync !== "function") {
      return false;
    }
    return M._wyd_send_skill_preset_sync(1, presetIdx, 0, 0, 0) !== 0;
  }

  function releaseAll() {
    for (const vk of Array.from(heldDirKeys)) {
      heldDirKeys.delete(vk);
      sendKey(WM_KEYUP, vk);
    }
  }

  return {
    applyJoystickVector,
    triggerSkillSlot,
    triggerTranscendenceSkill,
    triggerPotion,
    triggerTargetLock,
    switchSkillPreset,
    releaseAll,
  };
}
