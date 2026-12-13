export function createNpcShopDrawer({ rootDocument, bridge } = {}) {
  const doc = rootDocument;
  const root = doc.createElement("div");
  root.className = "wydm-drawer-section";
  root.setAttribute("data-drawer-content", "shop");

  const npcHeader = doc.createElement("div");
  npcHeader.className = "wydm-list-row";
  root.appendChild(npcHeader);

  const dialogBox = doc.createElement("div");
  dialogBox.className = "wydm-list-row";
  root.appendChild(dialogBox);

  const itemList = doc.createElement("div");
  itemList.className = "wydm-drawer-list";
  root.appendChild(itemList);

  const closeShopBtn = doc.createElement("button");
  closeShopBtn.type = "button";
  closeShopBtn.className = "wydm-secondary-btn";
  closeShopBtn.textContent = "关闭商店";
  closeShopBtn.setAttribute("data-action", "close-npc-shop");
  closeShopBtn.addEventListener("click", () => bridge?.shopClose?.());
  root.appendChild(closeShopBtn);

  function render(snapshot) {
    if (!snapshot) return;
    const npc = snapshot.npcDialog || {};
    const gold = snapshot.state?.player?.gold || 0;
    npcHeader.textContent = `${npc.npcName || "NPC 商店"} · 持有金币 ${gold}`;
    dialogBox.textContent = npc.dialogText || (npc.open ? "请选择要购买的商品或技能书" : "靠近 NPC 并点击交互打开商店");

    itemList.innerHTML = "";
    const items = npc.items || [];
    if (items.length === 0) {
      const empty = doc.createElement("div");
      empty.className = "wydm-list-row";
      empty.textContent = "当前商店暂无商品";
      itemList.appendChild(empty);
      return;
    }
    for (const item of items) {
      const row = doc.createElement("div");
      row.className = "wydm-list-row";
      row.setAttribute("data-shop-slot", String(item.slot ?? 0));

      const info = doc.createElement("span");
      info.textContent = `${item.name || `道具#${item.id}`} (#${item.id}) · ${item.price || 0} 金币`;
      row.appendChild(info);

      const buyBtn = doc.createElement("button");
      buyBtn.type = "button";
      buyBtn.className = "wydm-secondary-btn";
      buyBtn.textContent = "购买";
      buyBtn.setAttribute("data-buy-slot", String(item.slot ?? 0));
      buyBtn.addEventListener("click", () => bridge?.shopBuy?.(Number(item.slot ?? 0)));
      row.appendChild(buyBtn);

      itemList.appendChild(row);
    }
  }

  return {
    id: "shop",
    title: "NPC 商店与对话",
    root,
    render,
    dispose() {
      root.remove();
    },
  };
}
