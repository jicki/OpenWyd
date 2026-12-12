import { t } from "./i18n.mjs";

export const PRESET_COUNT = 3;
export const HOTBAR_SLOTS = 10;

function clampSkillId(val) {
  const n = Number.parseInt(String(val), 10);
  if (!Number.isFinite(n)) return -1;
  return Math.max(-1, Math.min(32767, n));
}

function truncateUtf8(str, maxBytes) {
  const encoder = new TextEncoder();
  let result = "";
  let used = 0;
  for (const ch of String(str || "")) {
    const len = encoder.encode(ch).length;
    if (used + len > maxBytes) break;
    result += ch;
    used += len;
  }
  return result;
}

function dispatchSkillPresetSave(M, presetIndex, slots, presetName) {
  if (!M || typeof M._wyd_send_skill_preset_sync !== "function") {
    return false;
  }
  const safeName = truncateUtf8(presetName, 23);
  const normalizedSlots = Array.from({ length: HOTBAR_SLOTS }, (_, i) => clampSkillId(slots[i]));

  if (typeof M._malloc === "function" && typeof M._free === "function" && M.HEAPU8) {
    const nameBytes = new TextEncoder().encode(safeName);
    const slotsPtr = M._malloc(normalizedSlots.length * 2);
    const namePtr = M._malloc(nameBytes.length + 1);
    if (!slotsPtr || !namePtr) {
      if (slotsPtr) M._free(slotsPtr);
      if (namePtr) M._free(namePtr);
      return false;
    }
    try {
      const view = new DataView(M.HEAPU8.buffer, M.HEAPU8.byteOffset + slotsPtr, normalizedSlots.length * 2);
      for (let i = 0; i < normalizedSlots.length; i += 1) {
        view.setInt16(i * 2, normalizedSlots[i], true);
      }
      M.HEAPU8.set(nameBytes, namePtr);
      M.HEAPU8[namePtr + nameBytes.length] = 0;
      return M._wyd_send_skill_preset_sync(0, presetIndex | 0, slotsPtr, normalizedSlots.length, namePtr) !== 0;
    } finally {
      M._free(slotsPtr);
      M._free(namePtr);
    }
  }
  return M._wyd_send_skill_preset_sync(0, presetIndex | 0, normalizedSlots, normalizedSlots.length, safeName) !== 0;
}

function dispatchSkillPresetSwitch(M, presetIndex) {
  if (!M || typeof M._wyd_send_skill_preset_sync !== "function") {
    return false;
  }
  return M._wyd_send_skill_preset_sync(1, presetIndex | 0, 0, 0, 0) !== 0;
}

export function createPresetEditor({
  doc = globalThis.document,
  getModule = () => globalThis.Module,
  getLocale = () => "en",
  onStatus = () => {},
} = {}) {
  const presets = [
    { name: "PvE Farm", slots: [1, 2, 3, 4, 5, 6, 7, 8, -1, -1] },
    { name: "Boss Burst", slots: [10, 11, 12, 13, 14, 15, -1, -1, -1, -1] },
    { name: "Royal PvP", slots: [20, 21, 22, 23, 24, 25, 26, -1, -1, -1] },
  ];
  let activeIndex = 0;
  let statusText = "";
  let statusTone = "info";
  let isComposingName = false;

  const root = doc.createElement("section");
  root.className = "wydm-panel wydm-preset-panel";
  root.setAttribute("data-panel-id", "presets");

  const heading = doc.createElement("h3");
  heading.className = "wydm-section-title";
  const subtitle = doc.createElement("p");
  subtitle.className = "wydm-section-subtitle";
  root.appendChild(heading);
  root.appendChild(subtitle);

  const tabBar = doc.createElement("div");
  tabBar.className = "wydm-subtabs";
  const tabBtns = [];
  for (let i = 0; i < PRESET_COUNT; i += 1) {
    const btn = doc.createElement("button");
    btn.type = "button";
    btn.className = "wydm-subtab-btn";
    btn.setAttribute("data-testid", `preset-tab-${i}`);
    btn.addEventListener("click", () => setActivePreset(i));
    tabBtns.push(btn);
    tabBar.appendChild(btn);
  }
  root.appendChild(tabBar);

  const nameField = doc.createElement("label");
  nameField.className = "wydm-field";
  const nameLabel = doc.createElement("span");
  const nameInput = doc.createElement("input");
  nameInput.type = "text";
  nameInput.maxLength = 23;
  nameInput.setAttribute("data-testid", "preset-name-input");
  nameField.appendChild(nameLabel);
  nameField.appendChild(nameInput);
  root.appendChild(nameField);

  const slotGrid = doc.createElement("div");
  slotGrid.className = "wydm-preset-grid";
  const slotControls = [];
  for (let i = 0; i < HOTBAR_SLOTS; i += 1) {
    const cell = doc.createElement("label");
    cell.className = "wydm-slot-cell";
    const lbl = doc.createElement("span");
    const inp = doc.createElement("input");
    inp.type = "number";
    inp.min = "-1";
    inp.max = "32767";
    inp.setAttribute("data-testid", `preset-slot-${i}`);
    inp.addEventListener("input", () => {
      const trimmed = String(inp.value ?? "").trim();
      if (trimmed === "" || trimmed === "-") return;
      setSlotSkill(i, trimmed, { forceInput: false });
    });
    const commitSlot = () => setSlotSkill(i, inp.value, { forceInput: true });
    inp.addEventListener("change", commitSlot);
    inp.addEventListener("blur", commitSlot);
    cell.appendChild(lbl);
    cell.appendChild(inp);
    slotControls.push({ lbl, inp });
    slotGrid.appendChild(cell);
  }
  root.appendChild(slotGrid);

  const actions = doc.createElement("div");
  actions.className = "wydm-actions";
  const saveBtn = doc.createElement("button");
  saveBtn.type = "button";
  saveBtn.className = "wydm-btn wydm-btn-primary";
  saveBtn.setAttribute("data-testid", "preset-save-btn");
  const switchBtn = doc.createElement("button");
  switchBtn.type = "button";
  switchBtn.className = "wydm-btn wydm-btn-secondary";
  switchBtn.setAttribute("data-testid", "preset-switch-btn");
  actions.appendChild(saveBtn);
  actions.appendChild(switchBtn);
  root.appendChild(actions);

  const statusLine = doc.createElement("div");
  statusLine.className = "wydm-status";
  statusLine.setAttribute("data-testid", "preset-status");
  root.appendChild(statusLine);

  function render({ forceInputs = false } = {}) {
    const loc = getLocale();
    const cur = presets[activeIndex];

    heading.textContent = t(loc, "preset.title");
    subtitle.textContent = t(loc, "preset.subtitle");
    nameLabel.textContent = t(loc, "preset.nameLabel");
    nameInput.placeholder = t(loc, "preset.namePlaceholder");
    if (forceInputs || (!isComposingName && doc.activeElement !== nameInput)) {
      nameInput.value = cur.name;
    }
    saveBtn.textContent = t(loc, "preset.save");
    switchBtn.textContent = t(loc, "preset.switch");

    tabBtns.forEach((btn, idx) => {
      btn.textContent = t(loc, "preset.tabLabel", { num: idx + 1 });
      btn.classList.toggle("is-active", idx === activeIndex);
      btn.setAttribute("aria-pressed", idx === activeIndex ? "true" : "false");
    });

    slotControls.forEach(({ lbl, inp }, idx) => {
      lbl.textContent = t(loc, "preset.slotLabel", { num: idx + 1 });
      if (forceInputs || doc.activeElement !== inp) {
        inp.value = String(cur.slots[idx]);
      }
    });

    statusLine.textContent = statusText;
    statusLine.className = `wydm-status is-${statusTone}`;
  }

  function setActivePreset(index) {
    if (!Number.isInteger(index) || index < 0 || index >= PRESET_COUNT) return false;
    activeIndex = index;
    isComposingName = false;
    render({ forceInputs: true });
    return true;
  }

  function setPresetName(name, { forceInput = true } = {}) {
    presets[activeIndex].name = truncateUtf8(name, 23);
    render({ forceInputs: forceInput });
  }

  function setSlotSkill(slotIndex, skillId, { forceInput = true } = {}) {
    if (!Number.isInteger(slotIndex) || slotIndex < 0 || slotIndex >= HOTBAR_SLOTS) return false;
    presets[activeIndex].slots[slotIndex] = clampSkillId(skillId);
    render({ forceInputs: forceInput });
    return true;
  }

  function saveActivePreset() {
    const cur = presets[activeIndex];
    const sent = dispatchSkillPresetSave(getModule(), activeIndex, cur.slots, cur.name);
    const loc = getLocale();
    if (sent) {
      statusTone = "ok";
      statusText = t(loc, "preset.savedStatus", { num: activeIndex + 1, name: cur.name || `#${activeIndex + 1}` });
    } else {
      statusTone = "warn";
      statusText = t(loc, "app.commandFailed");
    }
    onStatus(statusText, statusTone);
    render();
    return sent;
  }

  function switchActivePreset(index = activeIndex) {
    if (!Number.isInteger(index) || index < 0 || index >= PRESET_COUNT) return false;
    activeIndex = index;
    const sent = dispatchSkillPresetSwitch(getModule(), activeIndex);
    const loc = getLocale();
    if (sent) {
      statusTone = "ok";
      statusText = t(loc, "preset.switchedStatus", { num: activeIndex + 1 });
    } else {
      statusTone = "warn";
      statusText = t(loc, "app.commandFailed");
    }
    onStatus(statusText, statusTone);
    render({ forceInputs: true });
    return sent;
  }

  nameInput.addEventListener("compositionstart", () => {
    isComposingName = true;
  });
  nameInput.addEventListener("compositionend", () => {
    isComposingName = false;
    setPresetName(nameInput.value, { forceInput: true });
  });
  nameInput.addEventListener("input", (e) => {
    if (isComposingName || e?.isComposing) return;
    setPresetName(nameInput.value, { forceInput: false });
  });
  nameInput.addEventListener("blur", () => {
    isComposingName = false;
    setPresetName(nameInput.value, { forceInput: true });
  });
  saveBtn.addEventListener("click", () => saveActivePreset());
  switchBtn.addEventListener("click", () => switchActivePreset(activeIndex));

  render({ forceInputs: true });

  return {
    id: "presets",
    element: root,
    getState: () => ({
      activeIndex,
      presets: presets.map((p) => ({ name: p.name, slots: [...p.slots] })),
    }),
    setActivePreset,
    setPresetName,
    setSlotSkill,
    saveActivePreset,
    switchActivePreset,
    refresh: render,
    renderLocale: render,
  };
}
