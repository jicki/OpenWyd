const CLASS_NAMES_ZH = ["圣骑士", "魔导师", "驯兽师", "猎手", "战神"];
const CLASS_MASTER_ZH = {
  1: "凡人", // fallback
  2: "凡人",
  3: "天界",
  4: "神圣",
  5: "亚神",
};
const EQUIP_SLOT_NAMES_ZH = [
  "头部", "项链", "头盔", "铠甲", "护腿", "护手", "主手武器", "副手/盾牌",
  "戒指", "护符", "宝石", "徽章", "披风", "精灵", "坐骑", "时装",
];

export function createCharacterDrawer({ rootDocument, bridge } = {}) {
  const doc = rootDocument;
  const root = doc.createElement("div");
  root.className = "wydm-drawer-section";
  root.setAttribute("data-drawer-content", "character");

  const summaryCard = doc.createElement("div");
  summaryCard.className = "wydm-list-row";
  root.appendChild(summaryCard);

  const statsCard = doc.createElement("div");
  statsCard.className = "wydm-list-row";
  root.appendChild(statsCard);

  const equipTitle = doc.createElement("div");
  equipTitle.className = "wydm-drawer-subtitle";
  equipTitle.textContent = "已穿戴装备";
  root.appendChild(equipTitle);

  const equipList = doc.createElement("div");
  equipList.className = "wydm-drawer-list";
  root.appendChild(equipList);

  function render(snapshot) {
    if (!snapshot) return;
    const pl = snapshot.state?.player || {};
    const clsIdx = Math.max(0, Math.min(4, Number(pl.classId || 0)));
    const masterName = CLASS_MASTER_ZH[Number(pl.classMaster || 2)] || "凡人";
    summaryCard.textContent = `${pl.name || "冒险者"} · Lv.${pl.level || 0} ${CLASS_NAMES_ZH[clsIdx]} (${masterName})`;
    statsCard.textContent = `HP ${pl.hp || 0}/${pl.maxHp || 0} · MP ${pl.mp || 0}/${pl.maxMp || 0} · 属性点 ${pl.statPoints || 0} · 技能点 ${pl.skillPoints || 0} · 金币 ${pl.gold || 0}`;

    equipList.innerHTML = "";
    const equip = snapshot.inventory?.equip || [];
    if (equip.length === 0) {
      const empty = doc.createElement("div");
      empty.className = "wydm-list-row";
      empty.textContent = "暂无穿戴装备";
      equipList.appendChild(empty);
      return;
    }
    for (const item of equip) {
      const row = doc.createElement("div");
      row.className = "wydm-list-row";
      row.setAttribute("data-equip-slot", String(item.slot ?? 0));
      const slotLabel = EQUIP_SLOT_NAMES_ZH[item.slot] || `部位#${item.slot}`;
      const lvlTag = item.level > 0 ? ` +${item.level}` : "";
      const info = doc.createElement("span");
      info.textContent = `[${slotLabel}] ${item.name || `道具#${item.id}`}${lvlTag}`;
      row.appendChild(info);
      equipList.appendChild(row);
    }
  }

  return {
    id: "character",
    title: "角色与装备",
    root,
    render,
    dispose() {
      root.remove();
    },
  };
}
