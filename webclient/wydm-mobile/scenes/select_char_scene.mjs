const CLASS_CATALOG = [
  { id: 0, short: "TK", nameZh: "圣骑士", descZh: "圣盾近战 · 攻守兼备" },
  { id: 1, short: "FM", nameZh: "魔导师", descZh: "元素奥术 · 爆发治疗" },
  { id: 2, short: "BM", nameZh: "驯兽师", descZh: "野性变身 · 召唤协同" },
  { id: 3, short: "HT", nameZh: "猎手", descZh: "远程狙杀 · 迅捷暴击" },
  { id: 4, short: "WR", nameZh: "战神", descZh: "狂战先锋 · 破甲群攻" },
];

const RANDOM_PREFIXES = ["阿米亚", "铁血", "苍穹", "星辉", "烈焰", "寒霜", "破晓", "龙魂"];
const RANDOM_SUFFIXES = ["战神", "骑士", "剑圣", "魔导", "游侠", "统帅", "行者", "先锋"];

function stopCanvasBleed(el) {
  for (const type of ["pointerdown", "pointerup", "mousedown", "mouseup", "touchstart", "touchend", "click"]) {
    el.addEventListener(type, (ev) => {
      ev.stopPropagation?.();
    });
  }
}

export function createSelectCharScene({ rootDocument, bridge } = {}) {
  const doc = rootDocument;
  const root = doc.createElement("div");
  root.className = "wydm-selchar-shell";
  root.setAttribute("data-scene-root", "selectchar");

  // Left: 4 character slots
  const listCard = doc.createElement("div");
  listCard.className = "wydm-hud-card wydm-selchar-list";
  stopCanvasBleed(listCard);

  const listTitle = doc.createElement("div");
  listTitle.className = "wydm-quest-header";
  listTitle.textContent = "角色列表 (4 槽位)";
  listCard.appendChild(listTitle);

  const slotButtons = [];
  for (let i = 0; i < 4; i++) {
    const btn = doc.createElement("button");
    btn.type = "button";
    btn.className = "wydm-char-slot-btn";
    btn.setAttribute("data-char-slot", String(i));
    stopCanvasBleed(btn);
    listCard.appendChild(btn);
    slotButtons.push(btn);
  }
  root.appendChild(listCard);

  // Right: Selected character summary + Enter / Create buttons
  const actionCard = doc.createElement("div");
  actionCard.className = "wydm-hud-card wydm-selchar-actions";
  stopCanvasBleed(actionCard);

  const summaryEl = doc.createElement("div");
  summaryEl.className = "wydm-player-name";
  summaryEl.setAttribute("data-role", "selected-char-summary");

  const enterBtn = doc.createElement("button");
  enterBtn.type = "button";
  enterBtn.className = "wydm-primary-btn";
  enterBtn.setAttribute("data-action", "enter-world");
  enterBtn.textContent = "进入阿米亚世界";

  const openCreateBtn = doc.createElement("button");
  openCreateBtn.type = "button";
  openCreateBtn.className = "wydm-secondary-btn";
  openCreateBtn.setAttribute("data-action", "open-create-char");
  openCreateBtn.textContent = "创建新角色";

  const statusEl = doc.createElement("div");
  statusEl.className = "wydm-status-msg";
  statusEl.setAttribute("data-role", "selchar-status");

  actionCard.appendChild(summaryEl);
  actionCard.appendChild(enterBtn);
  actionCard.appendChild(openCreateBtn);
  actionCard.appendChild(statusEl);
  root.appendChild(actionCard);

  // Tiered 6-digit PIN modal (only shown when needsPinUnlock === true)
  const pinOverlay = doc.createElement("div");
  pinOverlay.className = "wydm-scene-overlay";
  pinOverlay.setAttribute("data-modal", "pin-unlock");
  pinOverlay.hidden = true;

  const pinCard = doc.createElement("div");
  pinCard.className = "wydm-pin-modal";
  stopCanvasBleed(pinCard);

  const pinTitle = doc.createElement("h3");
  pinTitle.className = "wydm-brand-title";
  pinTitle.textContent = "账号安全锁验证";
  const pinSub = doc.createElement("p");
  pinSub.className = "wydm-brand-sub";
  pinSub.textContent = "请输入 6 位数字二级密码解锁角色";

  const pinForm = doc.createElement("form");
  pinForm.setAttribute("data-form", "pin-unlock");
  const pinInput = doc.createElement("input");
  pinInput.type = "password";
  pinInput.className = "wydm-input";
  pinInput.placeholder = "6位数字密码";
  pinInput.setAttribute("maxlength", "6");
  pinInput.setAttribute("inputmode", "numeric");
  pinInput.setAttribute("data-field", "pin-input");

  const pinBtnRow = doc.createElement("div");
  pinBtnRow.className = "wydm-tab-row";
  const pinSubmitBtn = doc.createElement("button");
  pinSubmitBtn.type = "submit";
  pinSubmitBtn.className = "wydm-primary-btn";
  pinSubmitBtn.textContent = "确认解锁";
  const pinCancelBtn = doc.createElement("button");
  pinCancelBtn.type = "button";
  pinCancelBtn.className = "wydm-secondary-btn";
  pinCancelBtn.textContent = "取消";
  pinBtnRow.appendChild(pinSubmitBtn);
  pinBtnRow.appendChild(pinCancelBtn);

  pinForm.appendChild(pinInput);
  pinForm.appendChild(pinBtnRow);
  pinCard.appendChild(pinTitle);
  pinCard.appendChild(pinSub);
  pinCard.appendChild(pinForm);
  pinOverlay.appendChild(pinCard);
  root.appendChild(pinOverlay);

  // 5-Class CreateChar Modal
  const createOverlay = doc.createElement("div");
  createOverlay.className = "wydm-scene-overlay";
  createOverlay.setAttribute("data-modal", "create-char");
  createOverlay.hidden = true;

  const createCard = doc.createElement("div");
  createCard.className = "wydm-create-modal";
  stopCanvasBleed(createCard);

  const createTitle = doc.createElement("h3");
  createTitle.className = "wydm-brand-title";
  createTitle.textContent = "创建新角色";
  const createSub = doc.createElement("p");
  createSub.className = "wydm-brand-sub";
  createSub.textContent = "选择五大职业 · 支持中文角色名";

  const classGrid = doc.createElement("div");
  classGrid.className = "wydm-class-grid";
  const classButtons = CLASS_CATALOG.map((cls) => {
    const b = doc.createElement("button");
    b.type = "button";
    b.className = "wydm-class-btn";
    b.setAttribute("data-class-id", String(cls.id));
    b.textContent = `${cls.nameZh} ${cls.short}`;
    stopCanvasBleed(b);
    classGrid.appendChild(b);
    return b;
  });

  const classDesc = doc.createElement("div");
  classDesc.className = "wydm-brand-sub";

  const createForm = doc.createElement("form");
  createForm.setAttribute("data-form", "create-char");

  const nameGroup = doc.createElement("div");
  nameGroup.className = "wydm-field-group";
  const nameLabel = doc.createElement("label");
  nameLabel.textContent = "角色名称";
  const nameInput = doc.createElement("input");
  nameInput.type = "text";
  nameInput.className = "wydm-input";
  nameInput.placeholder = "输入中文或英文角色名";
  nameInput.setAttribute("data-field", "create-char-name");
  nameGroup.appendChild(nameLabel);
  nameGroup.appendChild(nameInput);

  const createBtnRow = doc.createElement("div");
  createBtnRow.className = "wydm-tab-row";
  const randomBtn = doc.createElement("button");
  randomBtn.type = "button";
  randomBtn.className = "wydm-secondary-btn";
  randomBtn.setAttribute("data-action", "random-name");
  randomBtn.textContent = "随机取名";
  const createSubmitBtn = doc.createElement("button");
  createSubmitBtn.type = "submit";
  createSubmitBtn.className = "wydm-primary-btn";
  createSubmitBtn.setAttribute("data-action", "submit-create-char");
  createSubmitBtn.textContent = "确认创建";
  const createCancelBtn = doc.createElement("button");
  createCancelBtn.type = "button";
  createCancelBtn.className = "wydm-secondary-btn";
  createCancelBtn.textContent = "返回";
  createBtnRow.appendChild(randomBtn);
  createBtnRow.appendChild(createSubmitBtn);
  createBtnRow.appendChild(createCancelBtn);

  createForm.appendChild(nameGroup);
  createForm.appendChild(createBtnRow);
  createCard.appendChild(createTitle);
  createCard.appendChild(createSub);
  createCard.appendChild(classGrid);
  createCard.appendChild(classDesc);
  createCard.appendChild(createForm);
  createOverlay.appendChild(createCard);
  root.appendChild(createOverlay);

  let selectedSlot = 0;
  let selectedClassId = 4; // Default to Warrior (战神) highlight, user can pick 0..4
  let latestSlots = [
    { slot: 0, name: "", level: 0, classId: 0, classMaster: 0 },
    { slot: 1, name: "", level: 0, classId: 0, classMaster: 0 },
    { slot: 2, name: "", level: 0, classId: 0, classMaster: 0 },
    { slot: 3, name: "", level: 0, classId: 0, classMaster: 0 },
  ];
  let needsPinUnlock = false;
  let nameComposing = false;
  let randomSeed = 0;

  function updateClassSelection(classId) {
    selectedClassId = Math.max(0, Math.min(4, Number(classId) || 0));
    classButtons.forEach((btn, idx) => {
      btn.classList.toggle("is-selected", idx === selectedClassId);
    });
    const info = CLASS_CATALOG[selectedClassId] || CLASS_CATALOG[0];
    classDesc.textContent = `${info.nameZh} (${info.short}) — ${info.descZh}`;
  }
  updateClassSelection(selectedClassId);

  classButtons.forEach((btn, idx) => {
    btn.addEventListener("click", () => updateClassSelection(idx));
  });

  function findFirstEmptySlot() {
    const empty = latestSlots.find((s) => !s || !s.name);
    return empty ? empty.slot : selectedSlot;
  }

  function openCreateModal(slotIndex) {
    selectedSlot = slotIndex !== undefined ? slotIndex : findFirstEmptySlot();
    createOverlay.hidden = false;
    statusEl.textContent = "";
  }

  slotButtons.forEach((btn, idx) => {
    btn.addEventListener("click", () => {
      selectedSlot = idx;
      const slotInfo = latestSlots[idx];
      renderSlotsAndSummary();
      if (!slotInfo || !slotInfo.name) {
        openCreateModal(idx);
      }
    });
  });

  openCreateBtn.addEventListener("click", () => openCreateModal(findFirstEmptySlot()));
  createCancelBtn.addEventListener("click", () => {
    createOverlay.hidden = true;
  });

  randomBtn.addEventListener("click", () => {
    const p = RANDOM_PREFIXES[randomSeed % RANDOM_PREFIXES.length];
    const s = RANDOM_SUFFIXES[Math.floor(randomSeed / RANDOM_PREFIXES.length) % RANDOM_SUFFIXES.length];
    randomSeed += 1;
    nameInput.value = `${p}${s}`;
  });

  nameInput.addEventListener("compositionstart", () => {
    nameComposing = true;
  });
  nameInput.addEventListener("compositionend", () => {
    nameComposing = false;
  });
  nameInput.addEventListener("keydown", (ev) => {
    if ((nameComposing || ev?.isComposing || ev?.keyCode === 229) && ev?.key === "Enter") {
      ev.preventDefault?.();
      ev.stopPropagation?.();
    }
  });

  createForm.addEventListener("submit", (ev) => {
    ev.preventDefault?.();
    if (nameComposing) return;
    const name = String(nameInput.value || "").trim();
    if (!name) {
      statusEl.textContent = "请输入角色名称";
      return;
    }
    bridge?.createChar?.(selectedSlot, name, selectedClassId);
    createOverlay.hidden = true;
    statusEl.textContent = `正在创建角色 ${name}...`;
  });

  enterBtn.addEventListener("click", () => {
    if (needsPinUnlock) {
      pinOverlay.hidden = false;
      statusEl.textContent = "请先完成 6 位安全锁验证";
      return;
    }
    const slotInfo = latestSlots[selectedSlot];
    if (!slotInfo || !slotInfo.name) {
      openCreateModal(selectedSlot);
      return;
    }
    statusEl.textContent = `正在进入游戏 (${slotInfo.name})...`;
    bridge?.selectChar?.(selectedSlot);
  });

  pinCancelBtn.addEventListener("click", () => {
    pinOverlay.hidden = true;
  });

  pinForm.addEventListener("submit", (ev) => {
    ev.preventDefault?.();
    const pin = String(pinInput.value || "").trim();
    if (!/^\d{6}$/.test(pin)) {
      statusEl.textContent = "请输入 6 位数字二级密码";
      return;
    }
    bridge?.submitPin?.(pin);
    statusEl.textContent = "正在验证安全锁...";
  });

  function renderSlotsAndSummary() {
    for (let i = 0; i < 4; i++) {
      const s = latestSlots[i] || { slot: i, name: "", level: 0, classId: 0 };
      const cls = CLASS_CATALOG[Math.max(0, Math.min(4, Number(s.classId || 0)))] || CLASS_CATALOG[0];
      slotButtons[i].classList.toggle("is-selected", i === selectedSlot);
      slotButtons[i].textContent = s.name
        ? `#${i + 1} ${s.name} · Lv.${s.level || 1} ${cls.nameZh}`
        : `#${i + 1} 空槽位 · 点击创建`;
    }
    const cur = latestSlots[selectedSlot];
    if (cur && cur.name) {
      const cls = CLASS_CATALOG[Math.max(0, Math.min(4, Number(cur.classId || 0)))] || CLASS_CATALOG[0];
      summaryEl.textContent = `${cur.name} · Lv.${cur.level || 1} · ${cls.nameZh}`;
    } else {
      summaryEl.textContent = `槽位 #${selectedSlot + 1} (未创建角色)`;
    }
  }

  function render(snapshot) {
    if (!snapshot) return;
    const st = snapshot.state || {};
    needsPinUnlock = Boolean(st.needsPinUnlock);
    if (!needsPinUnlock) {
      pinOverlay.hidden = true;
    }

    const incoming = Array.isArray(st.charSlots) ? st.charSlots : [];
    const normalized = [];
    for (let i = 0; i < 4; i++) {
      const found = incoming.find((c) => Number(c?.slot) === i) || incoming[i];
      normalized.push({
        slot: i,
        name: String(found?.name || ""),
        level: Number(found?.level || 0),
        classId: Number(found?.classId || 0),
        classMaster: Number(found?.classMaster || 0),
      });
    }
    latestSlots = normalized;

    // Auto-select first occupied slot if current slot is empty and any occupied slot exists
    if (!latestSlots[selectedSlot]?.name) {
      const firstOcc = latestSlots.find((s) => Boolean(s.name));
      if (firstOcc) selectedSlot = firstOcc.slot;
    }

    if (
      statusEl.textContent &&
      statusEl.textContent.startsWith("正在创建角色") &&
      latestSlots.some((s) => Boolean(s.name))
    ) {
      statusEl.textContent = "角色已创建，点击「进入阿米亚世界」";
    }

    renderSlotsAndSummary();
  }

  renderSlotsAndSummary();

  return {
    root,
    render,
    dispose() {
      root.remove();
    },
  };
}
