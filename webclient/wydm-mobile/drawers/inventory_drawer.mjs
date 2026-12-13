export function createInventoryDrawer({ rootDocument, bridge } = {}) {
  const doc = rootDocument;
  const root = doc.createElement("div");
  root.className = "wydm-drawer-section";
  root.setAttribute("data-drawer-content", "inventory");

  const headerRow = doc.createElement("div");
  headerRow.className = "wydm-list-row";
  root.appendChild(headerRow);

  const itemList = doc.createElement("div");
  itemList.className = "wydm-drawer-list";
  root.appendChild(itemList);

  function render(snapshot) {
    if (!snapshot) return;
    const gold = snapshot.state?.player?.gold || 0;
    const carry = snapshot.inventory?.carry || [];
    headerRow.textContent = `背包容量 ${carry.length}/60 · 金币 ${gold}`;

    itemList.innerHTML = "";
    if (carry.length === 0) {
      const empty = doc.createElement("div");
      empty.className = "wydm-list-row";
      empty.textContent = "背包为空";
      itemList.appendChild(empty);
      return;
    }
    for (const item of carry) {
      const row = doc.createElement("div");
      row.className = "wydm-list-row";
      row.setAttribute("data-carry-slot", String(item.slot ?? 0));

      const label = doc.createElement("span");
      const lvl = item.level > 0 ? ` +${item.level}` : "";
      const qty = item.count > 1 ? ` x${item.count}` : "";
      label.textContent = `#${item.slot} ${item.name || `道具#${item.id}`}${lvl}${qty}`;
      row.appendChild(label);

      const actions = doc.createElement("div");
      actions.className = "wydm-row-actions";

      const useBtn = doc.createElement("button");
      useBtn.type = "button";
      useBtn.className = "wydm-secondary-btn";
      useBtn.textContent = "使用/穿戴";
      useBtn.setAttribute("data-inv-use", String(item.slot ?? 0));
      useBtn.addEventListener("click", () => bridge?.inventoryAction?.(0, item.slot | 0, -1));
      actions.appendChild(useBtn);

      const dropBtn = doc.createElement("button");
      dropBtn.type = "button";
      dropBtn.className = "wydm-secondary-btn";
      dropBtn.textContent = "丢弃";
      dropBtn.setAttribute("data-inv-drop", String(item.slot ?? 0));
      dropBtn.addEventListener("click", () => bridge?.inventoryAction?.(1, item.slot | 0, -1));
      actions.appendChild(dropBtn);

      row.appendChild(actions);
      itemList.appendChild(row);
    }
  }

  return {
    id: "inventory",
    title: "背包",
    root,
    render,
    dispose() {
      root.remove();
    },
  };
}
