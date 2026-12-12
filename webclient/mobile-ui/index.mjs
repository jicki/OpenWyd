import { createJoystickController } from "./joystick.mjs";
import { createSkillWheelController } from "./skill_wheel.mjs";
import { createWasmInputBridge } from "./wasm_input_bridge.mjs";

export const FIELD_SCENE_TYPE = 30000;

export function isFieldHudVisibleForScene(sceneType) {
  // Keep HUD visible when sceneType is unknown/unavailable (e.g. unit tests without WASM).
  if (sceneType === null || sceneType === undefined) return true;
  const numeric = Number(sceneType);
  if (!Number.isFinite(numeric)) return true;
  return numeric === FIELD_SCENE_TYPE;
}

export function shouldMountMobileHud(win = globalThis.window) {
  if (!win) return false;
  const params = new URLSearchParams(win.location?.search || "");
  if (params.get("touch") === "1") return true;
  if (params.get("touch") === "0") return false;
  const coarse = win.matchMedia?.("(pointer: coarse)")?.matches === true;
  const touchPoints = Number(win.navigator?.maxTouchPoints || 0);
  return coarse || touchPoints > 0;
}

function isolateControlEvents(el) {
  for (const type of ["mousedown", "mouseup", "mousemove", "pointerup", "pointermove", "touchstart", "touchend"]) {
    el.addEventListener(type, (e) => {
      e.stopPropagation();
    });
  }
}

export function mountMobileHud({
  rootDocument = globalThis.document,
  getModule = () => globalThis.Module,
  pollIntervalMs = 200,
} = {}) {
  if (!rootDocument || rootDocument.getElementById("openwyd-mobile-hud")) {
    return null;
  }

  const linkId = "openwyd-mobile-hud-css";
  if (!rootDocument.getElementById(linkId)) {
    const link = rootDocument.createElement("link");
    link.id = linkId;
    link.rel = "stylesheet";
    link.href = new URL("./hud_layout.css", import.meta.url).href;
    rootDocument.head.appendChild(link);
  }

  const bridge = createWasmInputBridge(getModule);
  const hud = rootDocument.createElement("div");
  hud.id = "openwyd-mobile-hud";
  hud.setAttribute("data-openwyd-mobile-hud", "1");

  // Left: Multi-touch virtual joystick
  const joyZone = rootDocument.createElement("div");
  joyZone.className = "owm-zone owm-joystick-zone";
  joyZone.setAttribute("data-testid", "mobile-joystick");
  isolateControlEvents(joyZone);
  const knob = rootDocument.createElement("div");
  knob.className = "owm-joystick-knob";
  joyZone.appendChild(knob);

  const joystick = createJoystickController({
    maxRadius: 48,
    deadzone: 0.15,
    onChange(vec) {
      knob.style.transform = `translate(${Math.round(vec.dx * 42)}px, ${Math.round(vec.dy * 42)}px)`;
      bridge.applyJoystickVector(vec);
    },
  });

  const syncCenter = () => {
    const rect = joyZone.getBoundingClientRect();
    joystick.setCenter(rect.left + rect.width / 2, rect.top + rect.height / 2);
  };

  joyZone.addEventListener("pointerdown", (e) => {
    e.preventDefault();
    e.stopPropagation();
    if (joystick.getState().activePointerId !== null) return;
    syncCenter();
    if (joystick.handlePointerDown(e.pointerId, e.clientX, e.clientY)) {
      joyZone.setPointerCapture?.(e.pointerId);
    }
  });
  joyZone.addEventListener("pointermove", (e) => {
    e.preventDefault();
    e.stopPropagation();
    joystick.handlePointerMove(e.pointerId, e.clientX, e.clientY);
  });
  const endJoy = (e) => {
    e.preventDefault();
    e.stopPropagation();
    joystick.handlePointerUp(e.pointerId);
  };
  joyZone.addEventListener("pointerup", endJoy);
  joyZone.addEventListener("pointercancel", endJoy);
  joyZone.addEventListener("lostpointercapture", endJoy);

  // Right: Skill preset switcher + 6 main skills + 1 Transcendence skill
  const skillCluster = rootDocument.createElement("div");
  skillCluster.className = "owm-zone owm-skill-cluster";
  isolateControlEvents(skillCluster);

  const presetRow = rootDocument.createElement("div");
  presetRow.className = "owm-preset-row";
  const presetButtons = [];

  const skillGrid = rootDocument.createElement("div");
  skillGrid.className = "owm-skill-grid";
  const skillButtons = [];

  let cooldownTimer = null;

  const wheel = createSkillWheelController({
    onCast(evt) {
      if (evt.isTranscendence) {
        bridge.triggerTranscendenceSkill();
      } else {
        bridge.triggerSkillSlot(evt.slotIndex);
      }
      renderSkillButtons();
      scheduleCooldownRefresh();
    },
    onPresetSwitch(presetIdx) {
      bridge.switchSkillPreset(presetIdx);
      renderPresetButtons();
      renderSkillButtons();
      scheduleCooldownRefresh();
    },
    onPotion(kind) {
      bridge.triggerPotion(kind);
    },
    onTargetLock() {
      bridge.triggerTargetLock();
    },
  });

  function scheduleCooldownRefresh() {
    if (cooldownTimer !== null) return;
    const slots = wheel.getActiveSlots();
    const transId = wheel.getActivePreset().transcendenceSkillId;
    const anyCooling =
      slots.some((id) => wheel.isOnCooldown(id)) || wheel.isOnCooldown(transId);
    if (!anyCooling) return;
    cooldownTimer = setTimeout(() => {
      cooldownTimer = null;
      renderSkillButtons();
      scheduleCooldownRefresh();
    }, 250);
  }

  function renderPresetButtons() {
    const activeIdx = wheel.getActivePresetIndex();
    presetButtons.forEach((btn, idx) => {
      btn.classList.toggle("is-active", idx === activeIdx);
      btn.setAttribute("aria-pressed", idx === activeIdx ? "true" : "false");
    });
  }

  function renderSkillButtons() {
    const slots = wheel.getActiveSlots();
    skillButtons.forEach((btn, idx) => {
      const skillId = slots[idx];
      btn.textContent = `S${skillId}`;
      btn.classList.toggle("is-cooldown", wheel.isOnCooldown(skillId));
    });
    const transId = wheel.getActivePreset().transcendenceSkillId;
    transBtn.classList.toggle("is-cooldown", wheel.isOnCooldown(transId));
  }

  for (let i = 0; i < 3; i += 1) {
    const btn = rootDocument.createElement("button");
    btn.type = "button";
    btn.className = "owm-preset-btn";
    btn.textContent = `P${i + 1}`;
    btn.setAttribute("data-testid", `mobile-preset-${i}`);
    btn.addEventListener("pointerdown", (e) => {
      e.preventDefault();
      e.stopPropagation();
      wheel.switchPreset(i);
    });
    presetButtons.push(btn);
    presetRow.appendChild(btn);
  }

  for (let i = 0; i < 6; i += 1) {
    const btn = rootDocument.createElement("button");
    btn.type = "button";
    btn.className = "owm-skill-btn";
    btn.setAttribute("data-testid", `mobile-skill-${i}`);
    btn.addEventListener("pointerdown", (e) => {
      e.preventDefault();
      e.stopPropagation();
      wheel.triggerSlot(i);
    });
    skillButtons.push(btn);
    skillGrid.appendChild(btn);
  }

  const transBtn = rootDocument.createElement("button");
  transBtn.type = "button";
  transBtn.className = "owm-skill-btn is-transcendence";
  transBtn.textContent = "ULT";
  transBtn.setAttribute("data-testid", "mobile-transcendence");
  transBtn.addEventListener("pointerdown", (e) => {
    e.preventDefault();
    e.stopPropagation();
    wheel.triggerTranscendence();
  });

  skillCluster.appendChild(presetRow);
  skillCluster.appendChild(skillGrid);
  skillCluster.appendChild(transBtn);

  // Top-right quick utility bar (HP / MP / Lock Target)
  const quickBar = rootDocument.createElement("div");
  quickBar.className = "owm-zone owm-quick-bar";
  isolateControlEvents(quickBar);
  for (const [label, action, testId] of [
    ["HP", () => wheel.triggerPotion("hp"), "mobile-hp"],
    ["MP", () => wheel.triggerPotion("mp"), "mobile-mp"],
    ["LOCK", () => wheel.triggerTargetLock(), "mobile-lock"],
  ]) {
    const btn = rootDocument.createElement("button");
    btn.type = "button";
    btn.className = "owm-util-btn";
    btn.textContent = label;
    btn.setAttribute("data-testid", testId);
    btn.addEventListener("pointerdown", (e) => {
      e.preventDefault();
      e.stopPropagation();
      action();
    });
    quickBar.appendChild(btn);
  }

  const onWindowBlur = () => {
    const active = joystick.getState().activePointerId;
    if (active !== null) joystick.handlePointerUp(active);
    bridge.releaseAll();
  };
  globalThis.window?.addEventListener("blur", onWindowBlur);

  hud.appendChild(joyZone);
  hud.appendChild(skillCluster);
  hud.appendChild(quickBar);
  rootDocument.body.appendChild(hud);

  let lastFieldHudVisible = true;
  function readCurrentSceneType() {
    const mod = typeof getModule === "function" ? getModule() : null;
    if (!mod || typeof mod._wyd_get_scene_type !== "function") return null;
    const raw = Number(mod._wyd_get_scene_type());
    return Number.isFinite(raw) ? raw : null;
  }

  function syncSceneVisibility(explicitSceneType = undefined) {
    const sceneType =
      explicitSceneType !== undefined ? explicitSceneType : readCurrentSceneType();
    const visible = isFieldHudVisibleForScene(sceneType);
    hud.classList.toggle("is-hidden-off-field", !visible);
    hud.setAttribute("data-scene-visible", visible ? "1" : "0");
    if (lastFieldHudVisible && !visible) {
      const active = joystick.getState().activePointerId;
      if (active !== null) joystick.handlePointerUp(active);
      bridge.releaseAll();
    }
    lastFieldHudVisible = visible;
    return visible;
  }

  renderPresetButtons();
  renderSkillButtons();
  syncSceneVisibility();

  let scenePollTimer = null;
  if (pollIntervalMs > 0 && typeof setInterval === "function") {
    scenePollTimer = setInterval(() => {
      syncSceneVisibility();
    }, pollIntervalMs);
    scenePollTimer?.unref?.();
  }

  function unmount() {
    if (cooldownTimer !== null) {
      clearTimeout(cooldownTimer);
      cooldownTimer = null;
    }
    if (scenePollTimer !== null) {
      clearInterval(scenePollTimer);
      scenePollTimer = null;
    }
    globalThis.window?.removeEventListener("blur", onWindowBlur);
    bridge.releaseAll();
    hud.remove();
    if (globalThis.window && globalThis.window.openwydMobileHud === api) {
      delete globalThis.window.openwydMobileHud;
    }
  }

  const api = { hud, joystick, wheel, bridge, syncSceneVisibility, unmount };
  if (globalThis.window) globalThis.window.openwydMobileHud = api;
  return api;
}
