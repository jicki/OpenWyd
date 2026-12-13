import { PRESET_COUNT, HOTBAR_SLOTS } from "../../wydm-ui/preset_editor.mjs";

const MASTERY_NAMES_BY_CLASS = {
  0: ["信仰圣剑", "圣光守护", "神圣裁决"],
  1: ["元素火焰", "寒冰掌控", "秘法增幅"],
  2: ["自然召唤", "野兽变身", "元素契约"],
  3: ["生存陷阱", "狙击箭术", "暗影潜行"],
  4: ["狂战士", "先锋卫", "战神统帅"],
};

export function createSkillsDrawer({ rootDocument, bridge } = {}) {
  const doc = rootDocument;
  const root = doc.createElement("div");
  root.className = "wydm-drawer-section";
  root.setAttribute("data-drawer-content", "skills");

  let selectedPreset = 0;
  const presetSlots = [
    Array(HOTBAR_SLOTS).fill(-1),
    Array(HOTBAR_SLOTS).fill(-1),
    Array(HOTBAR_SLOTS).fill(-1),
  ];
  const presetNames = ["刷怪预设", "首领爆发", "竞技场预设"];

  const summaryRow = doc.createElement("div");
  summaryRow.className = "wydm-list-row";
  root.appendChild(summaryRow);

  const presetBar = doc.createElement("div");
  presetBar.className = "wydm-tab-row";
  const presetBtns = [];
  for (let i = 0; i < PRESET_COUNT; i += 1) {
    const btn = doc.createElement("button");
    btn.type = "button";
    btn.className = "wydm-tab-btn" + (i === 0 ? " is-active" : "");
    btn.textContent = `预设 ${i + 1}`;
    btn.setAttribute("data-preset-select", String(i));
    btn.addEventListener("click", () => {
      selectedPreset = i;
      presetBtns.forEach((b, idx) => b.classList.toggle("is-active", idx === selectedPreset));
      bridge?.setSkillPreset?.(1, selectedPreset, [], presetNames[selectedPreset]);
    });
    presetBtns.push(btn);
    presetBar.appendChild(btn);
  }
  root.appendChild(presetBar);

  const masteryRow = doc.createElement("div");
  masteryRow.className = "wydm-list-row";
  root.appendChild(masteryRow);

  const skillList = doc.createElement("div");
  skillList.className = "wydm-drawer-list";
  root.appendChild(skillList);

  function bindSkillToActivePreset(skillId) {
    const slots = presetSlots[selectedPreset];
    const existing = slots.indexOf(skillId);
    if (existing < 0) {
      const emptyIdx = slots.findIndex((s) => s < 0);
      if (emptyIdx >= 0) slots[emptyIdx] = skillId;
      else slots[0] = skillId;
    }
    bridge?.setSkillPreset?.(0, selectedPreset, [...slots], presetNames[selectedPreset]);
  }

  function render(snapshot) {
    if (!snapshot) return;
    const pl = snapshot.state?.player || {};
    const sk = snapshot.skills || {};
    const clsId = Number(sk.classId ?? pl.classId ?? 0);
    const masteryNames = MASTERY_NAMES_BY_CLASS[clsId] || MASTERY_NAMES_BY_CLASS[0];
    const masteries = Array.isArray(sk.masteries) && sk.masteries.length === 3 ? sk.masteries : [0, 0, 0];

    summaryRow.textContent = `技能点 ${pl.skillPoints || 0} · 当前预设 ${selectedPreset + 1}`;
    masteryRow.textContent = masteryNames.map((n, idx) => `${n} Lv.${masteries[idx] || 0}`).join("  |  ");

    skillList.innerHTML = "";
    const list = sk.skills || [];
    if (list.length === 0) {
      const empty = doc.createElement("div");
      empty.className = "wydm-list-row";
      empty.textContent = "暂无技能数据，进入游戏后自动同步";
      skillList.appendChild(empty);
      return;
    }
    for (const item of list) {
      const row = doc.createElement("div");
      row.className = "wydm-list-row";
      row.setAttribute("data-skill-id", String(item.id));

      const mName = masteryNames[item.mastery] || masteryNames[0];
      const info = doc.createElement("span");
      info.textContent = `[${mName}] ${item.name || `技能#${item.id}`} · MP ${item.mp || 0} · ${item.learned ? "已学" : "未学"}`;
      row.appendChild(info);

      const bindBtn = doc.createElement("button");
      bindBtn.type = "button";
      bindBtn.className = "wydm-secondary-btn";
      bindBtn.textContent = `装入预设${selectedPreset + 1}`;
      bindBtn.setAttribute("data-bind-skill", String(item.id));
      bindBtn.addEventListener("click", () => bindSkillToActivePreset(Number(item.id)));
      row.appendChild(bindBtn);

      skillList.appendChild(row);
    }
  }

  return {
    id: "skills",
    title: "技能与预设",
    root,
    render,
    dispose() {
      root.remove();
    },
  };
}
