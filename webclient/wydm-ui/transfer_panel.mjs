import { t } from "./i18n.mjs";

export const EQUIPMENT_PART_TYPES = Object.freeze([
  "weapon",
  "helm",
  "armor",
  "gloves",
  "boots",
  "shield",
  "ring",
  "amulet",
]);

function clampInt(value, min, max, fallback = min) {
  const n = Number.parseInt(String(value), 10);
  if (!Number.isFinite(n)) return fallback;
  return Math.max(min, Math.min(max, n));
}

export function validateTransferPairing({
  sourceSlot,
  sourcePart,
  targetSlot,
  targetPart,
  materialSlot,
  sourceGrade = 1,
  targetGrade = 1,
} = {}) {
  const src = Number.parseInt(String(sourceSlot), 10);
  const dst = Number.parseInt(String(targetSlot), 10);
  const mat = Number.parseInt(String(materialSlot), 10);

  if (
    !Number.isInteger(src) ||
    !Number.isInteger(dst) ||
    !Number.isInteger(mat) ||
    src < 0 ||
    src > 59 ||
    dst < 0 ||
    dst > 59 ||
    mat < 0 ||
    mat > 59
  ) {
    return { valid: false, reason: "slot_out_of_range" };
  }
  if (src === dst) {
    return { valid: false, reason: "same_slot" };
  }
  if (mat === src || mat === dst) {
    return { valid: false, reason: "material_alias" };
  }
  if (!sourcePart || !targetPart || sourcePart !== targetPart) {
    return { valid: false, reason: "cross_part" };
  }
  if (Number(targetGrade) < Number(sourceGrade)) {
    return { valid: false, reason: "grade_too_low" };
  }
  return { valid: true, reason: null };
}

function dispatchEquipTransfer(M, sourceSlot, targetSlot, materialSlot, idempotencyKey) {
  if (!M || typeof M._wyd_send_equip_transfer !== "function") {
    return false;
  }
  const boundedKey = String(idempotencyKey).slice(0, 39);
  if (typeof M._malloc === "function" && typeof M._free === "function" && M.HEAPU8) {
    const bytes = new TextEncoder().encode(boundedKey);
    const ptr = M._malloc(bytes.length + 1);
    if (!ptr) return false;
    try {
      M.HEAPU8.set(bytes, ptr);
      M.HEAPU8[ptr + bytes.length] = 0;
      return M._wyd_send_equip_transfer(sourceSlot | 0, targetSlot | 0, materialSlot | 0, ptr) !== 0;
    } finally {
      M._free(ptr);
    }
  }
  if (typeof M.ccall === "function") {
    return (
      M.ccall(
        "wyd_send_equip_transfer",
        "number",
        ["number", "number", "number", "string"],
        [sourceSlot | 0, targetSlot | 0, materialSlot | 0, boundedKey]
      ) !== 0
    );
  }
  return M._wyd_send_equip_transfer(sourceSlot | 0, targetSlot | 0, materialSlot | 0, boundedKey) !== 0;
}

export function createTransferPanel({
  doc = globalThis.document,
  getModule = () => globalThis.Module,
  getLocale = () => "en",
  onStatus = () => {},
} = {}) {
  let seq = 0;
  const state = {
    sourceSlot: 0,
    sourcePart: "weapon",
    sourceGrade: 2,
    targetSlot: 1,
    targetPart: "weapon",
    targetGrade: 2,
    materialSlot: 2,
    statusText: "",
    statusTone: "info",
  };

  const root = doc.createElement("section");
  root.className = "wydm-panel wydm-transfer-panel";
  root.setAttribute("data-panel-id", "transfer");

  const heading = doc.createElement("h3");
  heading.className = "wydm-section-title";
  const subtitle = doc.createElement("p");
  subtitle.className = "wydm-section-subtitle";
  root.appendChild(heading);
  root.appendChild(subtitle);

  const columns = doc.createElement("div");
  columns.className = "wydm-two-col";

  // Source Card
  const srcCard = doc.createElement("div");
  srcCard.className = "wydm-card";
  const srcTitle = doc.createElement("div");
  srcTitle.className = "wydm-card-title";

  const srcSlotField = doc.createElement("label");
  srcSlotField.className = "wydm-field";
  const srcSlotLabel = doc.createElement("span");
  const srcSlotInput = doc.createElement("input");
  srcSlotInput.type = "number";
  srcSlotInput.min = "0";
  srcSlotInput.max = "59";
  srcSlotInput.setAttribute("data-testid", "transfer-source-slot");
  srcSlotField.appendChild(srcSlotLabel);
  srcSlotField.appendChild(srcSlotInput);

  const srcPartField = doc.createElement("label");
  srcPartField.className = "wydm-field";
  const srcPartLabel = doc.createElement("span");
  const srcPartSelect = doc.createElement("select");
  srcPartSelect.setAttribute("data-testid", "transfer-source-part");
  const srcPartOptions = [];
  for (const part of EQUIPMENT_PART_TYPES) {
    const opt = doc.createElement("option");
    opt.value = part;
    srcPartOptions.push({ part, opt });
    srcPartSelect.appendChild(opt);
  }
  srcPartField.appendChild(srcPartLabel);
  srcPartField.appendChild(srcPartSelect);

  const srcGradeField = doc.createElement("label");
  srcGradeField.className = "wydm-field";
  const srcGradeLabel = doc.createElement("span");
  const srcGradeInput = doc.createElement("input");
  srcGradeInput.type = "number";
  srcGradeInput.min = "1";
  srcGradeInput.max = "5";
  srcGradeInput.setAttribute("data-testid", "transfer-source-grade");
  srcGradeField.appendChild(srcGradeLabel);
  srcGradeField.appendChild(srcGradeInput);

  srcCard.appendChild(srcTitle);
  srcCard.appendChild(srcSlotField);
  srcCard.appendChild(srcPartField);
  srcCard.appendChild(srcGradeField);

  // Target Card
  const dstCard = doc.createElement("div");
  dstCard.className = "wydm-card";
  const dstTitle = doc.createElement("div");
  dstTitle.className = "wydm-card-title";

  const dstSlotField = doc.createElement("label");
  dstSlotField.className = "wydm-field";
  const dstSlotLabel = doc.createElement("span");
  const dstSlotInput = doc.createElement("input");
  dstSlotInput.type = "number";
  dstSlotInput.min = "0";
  dstSlotInput.max = "59";
  dstSlotInput.setAttribute("data-testid", "transfer-target-slot");
  dstSlotField.appendChild(dstSlotLabel);
  dstSlotField.appendChild(dstSlotInput);

  const dstPartField = doc.createElement("label");
  dstPartField.className = "wydm-field";
  const dstPartLabel = doc.createElement("span");
  const dstPartSelect = doc.createElement("select");
  dstPartSelect.setAttribute("data-testid", "transfer-target-part");
  const dstPartOptions = [];
  for (const part of EQUIPMENT_PART_TYPES) {
    const opt = doc.createElement("option");
    opt.value = part;
    dstPartOptions.push({ part, opt });
    dstPartSelect.appendChild(opt);
  }
  dstPartField.appendChild(dstPartLabel);
  dstPartField.appendChild(dstPartSelect);

  const dstGradeField = doc.createElement("label");
  dstGradeField.className = "wydm-field";
  const dstGradeLabel = doc.createElement("span");
  const dstGradeInput = doc.createElement("input");
  dstGradeInput.type = "number";
  dstGradeInput.min = "1";
  dstGradeInput.max = "5";
  dstGradeInput.setAttribute("data-testid", "transfer-target-grade");
  dstGradeField.appendChild(dstGradeLabel);
  dstGradeField.appendChild(dstGradeInput);

  dstCard.appendChild(dstTitle);
  dstCard.appendChild(dstSlotField);
  dstCard.appendChild(dstPartField);
  dstCard.appendChild(dstGradeField);

  columns.appendChild(srcCard);
  columns.appendChild(dstCard);
  root.appendChild(columns);

  // Material row + guard banner
  const matRow = doc.createElement("div");
  matRow.className = "wydm-inline-row";
  const matField = doc.createElement("label");
  matField.className = "wydm-field";
  const matLabel = doc.createElement("span");
  const matInput = doc.createElement("input");
  matInput.type = "number";
  matInput.min = "0";
  matInput.max = "59";
  matInput.setAttribute("data-testid", "transfer-material-slot");
  matField.appendChild(matLabel);
  matField.appendChild(matInput);
  matRow.appendChild(matField);
  root.appendChild(matRow);

  const guardBanner = doc.createElement("div");
  guardBanner.className = "wydm-guard-banner";
  guardBanner.setAttribute("data-testid", "transfer-guard-banner");
  root.appendChild(guardBanner);

  const actions = doc.createElement("div");
  actions.className = "wydm-actions";
  const confirmBtn = doc.createElement("button");
  confirmBtn.type = "button";
  confirmBtn.className = "wydm-btn wydm-btn-primary";
  confirmBtn.setAttribute("data-testid", "transfer-confirm-btn");
  actions.appendChild(confirmBtn);
  root.appendChild(actions);

  const statusLine = doc.createElement("div");
  statusLine.className = "wydm-status";
  statusLine.setAttribute("data-testid", "transfer-status");
  root.appendChild(statusLine);

  function render({ forceInputs = false } = {}) {
    const loc = getLocale();
    const validation = validateTransferPairing(state);

    heading.textContent = t(loc, "transfer.title");
    subtitle.textContent = t(loc, "transfer.subtitle");
    srcTitle.textContent = t(loc, "transfer.sourceGroup");
    dstTitle.textContent = t(loc, "transfer.targetGroup");
    srcSlotLabel.textContent = t(loc, "transfer.sourceSlot");
    dstSlotLabel.textContent = t(loc, "transfer.targetSlot");
    matLabel.textContent = t(loc, "transfer.materialSlot");
    srcPartLabel.textContent = t(loc, "transfer.partType");
    dstPartLabel.textContent = t(loc, "transfer.partType");
    srcGradeLabel.textContent = t(loc, "transfer.grade");
    dstGradeLabel.textContent = t(loc, "transfer.grade");
    confirmBtn.textContent = t(loc, "transfer.confirm");

    for (const { part, opt } of srcPartOptions) opt.textContent = t(loc, `part.${part}`);
    for (const { part, opt } of dstPartOptions) opt.textContent = t(loc, `part.${part}`);

    if (forceInputs || doc.activeElement !== srcSlotInput) srcSlotInput.value = String(state.sourceSlot);
    srcPartSelect.value = state.sourcePart;
    if (forceInputs || doc.activeElement !== srcGradeInput) srcGradeInput.value = String(state.sourceGrade);
    if (forceInputs || doc.activeElement !== dstSlotInput) dstSlotInput.value = String(state.targetSlot);
    dstPartSelect.value = state.targetPart;
    if (forceInputs || doc.activeElement !== dstGradeInput) dstGradeInput.value = String(state.targetGrade);
    if (forceInputs || doc.activeElement !== matInput) matInput.value = String(state.materialSlot);

    confirmBtn.disabled = !validation.valid;
    if (validation.valid) {
      confirmBtn.removeAttribute("disabled");
      guardBanner.className = "wydm-guard-banner is-valid";
      guardBanner.textContent = t(loc, "transfer.ready");
    } else {
      confirmBtn.setAttribute("disabled", "true");
      guardBanner.className = "wydm-guard-banner is-invalid";
      guardBanner.textContent = t(loc, `transfer.err.${validation.reason}`);
    }

    statusLine.textContent = state.statusText;
    statusLine.className = `wydm-status is-${state.statusTone}`;
  }

  function setState(patch = {}, { forceInputs = true } = {}) {
    if (patch.sourceSlot !== undefined) state.sourceSlot = clampInt(patch.sourceSlot, 0, 59, state.sourceSlot);
    if (patch.targetSlot !== undefined) state.targetSlot = clampInt(patch.targetSlot, 0, 59, state.targetSlot);
    if (patch.materialSlot !== undefined) state.materialSlot = clampInt(patch.materialSlot, 0, 59, state.materialSlot);
    if (patch.sourcePart !== undefined && EQUIPMENT_PART_TYPES.includes(patch.sourcePart)) {
      state.sourcePart = patch.sourcePart;
    }
    if (patch.targetPart !== undefined && EQUIPMENT_PART_TYPES.includes(patch.targetPart)) {
      state.targetPart = patch.targetPart;
    }
    if (patch.sourceGrade !== undefined) state.sourceGrade = clampInt(patch.sourceGrade, 1, 5, state.sourceGrade);
    if (patch.targetGrade !== undefined) state.targetGrade = clampInt(patch.targetGrade, 1, 5, state.targetGrade);
    render({ forceInputs });
  }

  function submitTransfer() {
    const validation = validateTransferPairing(state);
    if (!validation.valid) {
      render();
      return false;
    }
    seq += 1;
    const key = `xfer-${state.sourceSlot}-${state.targetSlot}-${Date.now()}-${seq}`;
    const sent = dispatchEquipTransfer(
      getModule(),
      state.sourceSlot,
      state.targetSlot,
      state.materialSlot,
      key
    );
    const loc = getLocale();
    if (sent) {
      state.statusTone = "ok";
      state.statusText = t(loc, "transfer.sentStatus", {
        src: state.sourceSlot,
        dst: state.targetSlot,
      });
    } else {
      state.statusTone = "warn";
      state.statusText = t(loc, "app.commandFailed");
    }
    onStatus(state.statusText, state.statusTone);
    render();
    return sent;
  }

  function bindNumericField(inputEl, key) {
    inputEl.addEventListener("input", () => {
      const trimmed = String(inputEl.value ?? "").trim();
      if (trimmed === "") return;
      setState({ [key]: trimmed }, { forceInputs: false });
    });
    const commit = () => setState({ [key]: inputEl.value }, { forceInputs: true });
    inputEl.addEventListener("change", commit);
    inputEl.addEventListener("blur", commit);
  }

  bindNumericField(srcSlotInput, "sourceSlot");
  srcPartSelect.addEventListener("change", () => setState({ sourcePart: srcPartSelect.value }, { forceInputs: false }));
  bindNumericField(srcGradeInput, "sourceGrade");
  bindNumericField(dstSlotInput, "targetSlot");
  dstPartSelect.addEventListener("change", () => setState({ targetPart: dstPartSelect.value }, { forceInputs: false }));
  bindNumericField(dstGradeInput, "targetGrade");
  bindNumericField(matInput, "materialSlot");
  confirmBtn.addEventListener("click", () => submitTransfer());

  render({ forceInputs: true });

  return {
    id: "transfer",
    element: root,
    getState: () => ({ ...state, validation: validateTransferPairing(state) }),
    setState,
    submitTransfer,
    refresh: render,
    renderLocale: render,
  };
}
