import { createJoystickController } from "./joystick.mjs";
import { createSkillWheelController } from "./skill_wheel.mjs";
import { createWasmInputBridge } from "./wasm_input_bridge.mjs";

export function shouldMountMobileHud(win = globalThis.window) {
  if (!win) return false;
  const params = new URLSearchParams(win.location?.search || "");
  if (params.get("touch") === "1") return true;
  if (params.get("touch") === "0") return false;
  const coarse = win.matchMedia?.("(pointer: coarse)")?.matches === true;
  const touchPoints = Number(win.navigator?.maxTouchPoints || 0);
  return coarse || touchPoints > 0;
}

export function mountMobileHud({
  rootDocument = globalThis.document,
  getModule = () => globalThis.Module,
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
    syncCenter();
    joyZone.setPointerCapture?.(e.pointerId);
    joystick.handlePointerDown(e.pointerId, e.clientX, e.clientY);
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

  // Right: Skill preset switcher + 6 main skills + 1 Transcendence skill
  const skillCluster = rootDocument.createElement("div");
  skillCluster.className = "owm-zone owm-skill-cluster";

  const presetRow = rootDocument.createElement("div");
  presetRow.className = "owm-preset-row";
  const presetButtons = [];

  const skillGrid = rootDocument.createElement("div");
  skillGrid.className = "owm-skill-grid";
  const skillButtons = [];

  const wheel = createSkillWheelController({
    onCast(evt) {
      if (evt.isTranscendence) {
        bridge.triggerTranscendenceSkill();
      } else {
        bridge.triggerSkillSlot(evt.slotIndex);
      }
      renderSkillButtons();
    },
    onPresetSwitch() {
      renderPresetButtons();
      renderSkillButtons();
    },
    onPotion(kind) {
      bridge.triggerPotion(kind);
    },
    onTargetLock() {
      bridge.triggerTargetLock();
    },
  });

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

  hud.appendChild(joyZone);
  hud.appendChild(skillCluster);
  hud.appendChild(quickBar);
  rootDocument.body.appendChild(hud);

  renderPresetButtons();
  renderSkillButtons();

  const api = { hud, joystick, wheel, bridge };
  globalThis.window && (globalThis.window.openwydMobileHud = api);
  return api;
}
