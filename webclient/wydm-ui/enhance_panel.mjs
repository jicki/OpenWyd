import { t } from "./i18n.mjs";

export const ENHANCE_MAX_LEVEL = 15;
export const ENHANCE_SAFE_LEVEL = 5;
export const ENHANCE_BREAK_START_LEVEL = 12;

export const ENHANCE_LEVEL_TABLE = Object.freeze([
  { rate: 1.0, pityMax: 1 },
  { rate: 1.0, pityMax: 1 },
  { rate: 1.0, pityMax: 1 },
  { rate: 1.0, pityMax: 1 },
  { rate: 1.0, pityMax: 1 },
  { rate: 1.0, pityMax: 1 },
  { rate: 0.75, pityMax: 4 },
  { rate: 0.65, pityMax: 4 },
  { rate: 0.55, pityMax: 4 },
  { rate: 0.45, pityMax: 4 },
  { rate: 0.35, pityMax: 6 },
  { rate: 0.25, pityMax: 6 },
  { rate: 0.18, pityMax: 10 },
  { rate: 0.12, pityMax: 10 },
  { rate: 0.08, pityMax: 10 },
]);

function clampInt(value, min, max, fallback = min) {
  const n = Number.parseInt(String(value), 10);
  if (!Number.isFinite(n)) return fallback;
  return Math.max(min, Math.min(max, n));
}

export function getEnhancePitySummary({ currentLevel = 0, pityCount = 0 } = {}) {
  const lvl = clampInt(currentLevel, 0, ENHANCE_MAX_LEVEL - 1, 0);
  const row = ENHANCE_LEVEL_TABLE[lvl] || ENHANCE_LEVEL_TABLE[0];
  const pityMax = Math.max(1, row.pityMax);
  const clampedPity = clampInt(pityCount, 0, pityMax, 0);
  const guaranteedNext = clampedPity >= pityMax || row.rate >= 1.0;
  const pityRatio = pityMax > 0 ? Math.min(1, clampedPity / pityMax) : 1;
  const baseRatePercent = Math.round(row.rate * 100);
  return {
    currentLevel: lvl,
    maxLevel: ENHANCE_MAX_LEVEL,
    pityCount: clampedPity,
    pityMax,
    pityRatio,
    pityPercent: Math.round(pityRatio * 100),
    guaranteedNext,
    baseRatePercent,
    effectiveRatePercent: guaranteedNext ? 100 : baseRatePercent,
    isSafeZone: lvl <= ENHANCE_SAFE_LEVEL,
    canBreak: lvl >= ENHANCE_BREAK_START_LEVEL,
  };
}

function dispatchEnhanceV2(M, carrySlot, useProtection, idempotencyKey) {
  if (!M || typeof M._wyd_send_equip_enhance_v2 !== "function") {
    return false;
  }
  if (typeof M._malloc === "function" && typeof M._free === "function" && M.HEAPU8) {
    const bytes = new TextEncoder().encode(String(idempotencyKey).slice(0, 39));
    const ptr = M._malloc(bytes.length + 1);
    if (!ptr) return false;
    try {
      M.HEAPU8.set(bytes, ptr);
      M.HEAPU8[ptr + bytes.length] = 0;
      return M._wyd_send_equip_enhance_v2(carrySlot | 0, useProtection ? 1 : 0, ptr) !== 0;
    } finally {
      M._free(ptr);
    }
  }
  if (typeof M.ccall === "function") {
    return (
      M.ccall(
        "wyd_send_equip_enhance_v2",
        "number",
        ["number", "number", "string"],
        [carrySlot | 0, useProtection ? 1 : 0, String(idempotencyKey).slice(0, 39)]
      ) !== 0
    );
  }
  return M._wyd_send_equip_enhance_v2(carrySlot | 0, useProtection ? 1 : 0, idempotencyKey) !== 0;
}

export function createEnhancePanel({
  doc = globalThis.document,
  getModule = () => globalThis.Module,
  getLocale = () => "en",
  onStatus = () => {},
} = {}) {
  let seq = 0;
  const state = {
    carrySlot: 0,
    currentLevel: 6,
    pityCount: 0,
    useProtection: true,
    statusText: "",
    statusTone: "info",
  };

  const root = doc.createElement("section");
  root.className = "wydm-panel wydm-enhance-panel";
  root.setAttribute("data-panel-id", "enhance");

  const heading = doc.createElement("h3");
  heading.className = "wydm-section-title";
  const subtitle = doc.createElement("p");
  subtitle.className = "wydm-section-subtitle";
  root.appendChild(heading);
  root.appendChild(subtitle);

  const formGrid = doc.createElement("div");
  formGrid.className = "wydm-form-grid";

  // Carry slot selector
  const slotField = doc.createElement("label");
  slotField.className = "wydm-field";
  const slotLabel = doc.createElement("span");
  const slotInput = doc.createElement("input");
  slotInput.type = "number";
  slotInput.min = "0";
  slotInput.max = "59";
  slotInput.value = String(state.carrySlot);
  slotInput.setAttribute("data-testid", "enhance-slot-input");
  slotField.appendChild(slotLabel);
  slotField.appendChild(slotInput);

  // Current level preview
  const lvlField = doc.createElement("label");
  lvlField.className = "wydm-field";
  const lvlLabel = doc.createElement("span");
  const lvlSelect = doc.createElement("select");
  lvlSelect.setAttribute("data-testid", "enhance-level-select");
  for (let lv = 0; lv < ENHANCE_MAX_LEVEL; lv += 1) {
    const opt = doc.createElement("option");
    opt.value = String(lv);
    opt.textContent = `+${lv} -> +${lv + 1}`;
    lvlSelect.appendChild(opt);
  }
  lvlSelect.value = String(state.currentLevel);
  lvlField.appendChild(lvlLabel);
  lvlField.appendChild(lvlSelect);

  // Pity fail counter input
  const pityField = doc.createElement("label");
  pityField.className = "wydm-field";
  const pityInputLabel = doc.createElement("span");
  const pityInput = doc.createElement("input");
  pityInput.type = "number";
  pityInput.min = "0";
  pityInput.max = "10";
  pityInput.value = String(state.pityCount);
  pityInput.setAttribute("data-testid", "enhance-pity-input");
  pityField.appendChild(pityInputLabel);
  pityField.appendChild(pityInput);

  formGrid.appendChild(slotField);
  formGrid.appendChild(lvlField);
  formGrid.appendChild(pityField);
  root.appendChild(formGrid);

  // Protection toggle
  const protLabel = doc.createElement("label");
  protLabel.className = "wydm-checkbox";
  const protCheckbox = doc.createElement("input");
  protCheckbox.type = "checkbox";
  protCheckbox.checked = state.useProtection;
  protCheckbox.setAttribute("data-testid", "enhance-protection-toggle");
  const protText = doc.createElement("span");
  protLabel.appendChild(protCheckbox);
  protLabel.appendChild(protText);
  root.appendChild(protLabel);

  // Summary card with rate & deterministic pity bar
  const summaryCard = doc.createElement("div");
  summaryCard.className = "wydm-card";

  const metricsRow = doc.createElement("div");
  metricsRow.className = "wydm-metric-row";
  const rateWrap = doc.createElement("div");
  rateWrap.className = "wydm-metric";
  const rateLabel = doc.createElement("span");
  rateLabel.className = "wydm-metric-label";
  const rateValue = doc.createElement("strong");
  rateValue.className = "wydm-metric-value";
  rateValue.setAttribute("data-testid", "enhance-rate-value");
  rateWrap.appendChild(rateLabel);
  rateWrap.appendChild(rateValue);

  const badgeWrap = doc.createElement("div");
  badgeWrap.className = "wydm-badge-row";
  const riskBadge = doc.createElement("span");
  riskBadge.className = "wydm-badge";
  riskBadge.setAttribute("data-testid", "enhance-risk-badge");
  const guaranteedBadge = doc.createElement("span");
  guaranteedBadge.className = "wydm-badge is-gold";
  guaranteedBadge.setAttribute("data-testid", "enhance-guaranteed-badge");
  badgeWrap.appendChild(riskBadge);
  badgeWrap.appendChild(guaranteedBadge);

  metricsRow.appendChild(rateWrap);
  metricsRow.appendChild(badgeWrap);
  summaryCard.appendChild(metricsRow);

  const pityHead = doc.createElement("div");
  pityHead.className = "wydm-bar-header";
  const pityTitle = doc.createElement("span");
  const pityCounter = doc.createElement("span");
  pityCounter.setAttribute("data-testid", "enhance-pity-counter");
  pityHead.appendChild(pityTitle);
  pityHead.appendChild(pityCounter);

  const pityTrack = doc.createElement("div");
  pityTrack.className = "wydm-progress-track";
  const pityFill = doc.createElement("div");
  pityFill.className = "wydm-progress-fill";
  pityFill.setAttribute("data-testid", "enhance-pity-fill");
  pityTrack.appendChild(pityFill);

  summaryCard.appendChild(pityHead);
  summaryCard.appendChild(pityTrack);
  root.appendChild(summaryCard);

  // Action bar + status
  const actions = doc.createElement("div");
  actions.className = "wydm-actions";
  const submitBtn = doc.createElement("button");
  submitBtn.type = "button";
  submitBtn.className = "wydm-btn wydm-btn-primary";
  submitBtn.setAttribute("data-testid", "enhance-submit-btn");
  actions.appendChild(submitBtn);
  root.appendChild(actions);

  const statusLine = doc.createElement("div");
  statusLine.className = "wydm-status";
  statusLine.setAttribute("data-testid", "enhance-status");
  root.appendChild(statusLine);

  function render({ forceInputs = false } = {}) {
    const loc = getLocale();
    const summary = getEnhancePitySummary({
      currentLevel: state.currentLevel,
      pityCount: state.pityCount,
    });
    state.currentLevel = summary.currentLevel;
    state.pityCount = summary.pityCount;

    heading.textContent = t(loc, "enhance.title");
    subtitle.textContent = t(loc, "enhance.subtitle");
    slotLabel.textContent = t(loc, "enhance.carrySlot");
    lvlLabel.textContent = t(loc, "enhance.currentLevel");
    pityInputLabel.textContent = t(loc, "enhance.pityCount");
    protText.textContent = t(loc, "enhance.protection");
    rateLabel.textContent = t(loc, "enhance.successRate");
    pityTitle.textContent = t(loc, "enhance.pityProgress");
    submitBtn.textContent = t(loc, "enhance.submit");

    if (forceInputs || doc.activeElement !== slotInput) {
      slotInput.value = String(state.carrySlot);
    }
    lvlSelect.value = String(summary.currentLevel);
    pityInput.max = String(summary.pityMax);
    if (forceInputs || doc.activeElement !== pityInput) {
      pityInput.value = String(summary.pityCount);
    }
    protCheckbox.checked = Boolean(state.useProtection);

    rateValue.textContent = `${summary.effectiveRatePercent}%`;
    pityCounter.textContent = t(loc, "enhance.pityCounter", {
      current: summary.pityCount,
      max: summary.pityMax,
    });
    pityFill.style.width = `${summary.pityPercent}%`;

    riskBadge.className = "wydm-badge";
    if (summary.isSafeZone) {
      riskBadge.classList.add("is-safe");
      riskBadge.textContent = t(loc, "enhance.badgeSafe");
    } else if (summary.canBreak) {
      riskBadge.classList.add("is-danger");
      riskBadge.textContent = t(loc, "enhance.badgeRisk");
    } else {
      riskBadge.classList.add("is-neutral");
      riskBadge.textContent = t(loc, "enhance.badgeStandard");
    }

    guaranteedBadge.style.display = summary.guaranteedNext ? "inline-flex" : "none";
    guaranteedBadge.textContent = t(loc, "enhance.badgeGuaranteed");

    statusLine.textContent = state.statusText;
    statusLine.className = `wydm-status is-${state.statusTone}`;
  }

  function setState(patch = {}, { forceInputs = true } = {}) {
    if (patch.carrySlot !== undefined) state.carrySlot = clampInt(patch.carrySlot, 0, 59, state.carrySlot);
    if (patch.currentLevel !== undefined) state.currentLevel = clampInt(patch.currentLevel, 0, ENHANCE_MAX_LEVEL - 1, state.currentLevel);
    if (patch.pityCount !== undefined) state.pityCount = clampInt(patch.pityCount, 0, 10, state.pityCount);
    if (patch.useProtection !== undefined) state.useProtection = Boolean(patch.useProtection);
    render({ forceInputs });
  }

  function submitEnhance() {
    seq += 1;
    const key = `enh-${state.carrySlot}-${Date.now()}-${seq}`;
    const sent = dispatchEnhanceV2(getModule(), state.carrySlot, state.useProtection, key);
    const loc = getLocale();
    if (sent) {
      state.statusTone = "ok";
      state.statusText = t(loc, "enhance.sentStatus", { slot: state.carrySlot });
    } else {
      state.statusTone = "warn";
      state.statusText = t(loc, "app.commandFailed");
    }
    onStatus(state.statusText, state.statusTone);
    render();
    return sent;
  }

  slotInput.addEventListener("input", () => {
    const trimmed = String(slotInput.value ?? "").trim();
    if (trimmed === "") return;
    setState({ carrySlot: trimmed }, { forceInputs: false });
  });
  slotInput.addEventListener("change", () => setState({ carrySlot: slotInput.value }, { forceInputs: true }));
  slotInput.addEventListener("blur", () => setState({ carrySlot: slotInput.value }, { forceInputs: true }));
  lvlSelect.addEventListener("change", () => setState({ currentLevel: lvlSelect.value }, { forceInputs: true }));
  pityInput.addEventListener("input", () => {
    const trimmed = String(pityInput.value ?? "").trim();
    if (trimmed === "") return;
    setState({ pityCount: trimmed }, { forceInputs: false });
  });
  pityInput.addEventListener("change", () => setState({ pityCount: pityInput.value }, { forceInputs: true }));
  pityInput.addEventListener("blur", () => setState({ pityCount: pityInput.value }, { forceInputs: true }));
  protCheckbox.addEventListener("change", () => setState({ useProtection: protCheckbox.checked }, { forceInputs: false }));
  submitBtn.addEventListener("click", () => submitEnhance());

  render({ forceInputs: true });

  return {
    id: "enhance",
    element: root,
    getState: () => ({ ...state, summary: getEnhancePitySummary(state) }),
    setState,
    submitEnhance,
    refresh: render,
    renderLocale: render,
  };
}
