import { createCharacterDrawer } from "./character_drawer.mjs";
import { createInventoryDrawer } from "./inventory_drawer.mjs";
import { createSkillsDrawer } from "./skills_drawer.mjs";
import { createNpcShopDrawer } from "./npc_shop_drawer.mjs";
import { createSettingsDrawer } from "./settings_drawer.mjs";
import { createLiveOpsDrawer } from "./liveops_drawer.mjs";
import { getEnhancePitySummary } from "../../wydm-ui/enhance_panel.mjs";
import { validateTransferPairing } from "../../wydm-ui/transfer_panel.mjs";
import { parseSeasonProgress, evaluateTierClaimState } from "../../wydm-ui/season_pass_panel.mjs";
import { clampAutoHuntConfig } from "../../wydm-ui/arena_autohunt_panel.mjs";

function stopEventBleed(el) {
  for (const type of [
    "pointerdown",
    "pointerup",
    "mousedown",
    "mouseup",
    "touchstart",
    "touchend",
    "click",
    "keydown",
    "keyup",
  ]) {
    el.addEventListener(type, (ev) => {
      ev.stopPropagation?.();
    });
  }
}

function createEnhanceTransferDrawer({ rootDocument, bridge }) {
  const doc = rootDocument;
  const root = doc.createElement("div");
  root.className = "wydm-drawer-section";
  root.setAttribute("data-drawer-content", "enhance");

  let seq = 0;
  const pityInfo = doc.createElement("div");
  pityInfo.className = "wydm-list-row";
  const summary = getEnhancePitySummary({ currentLevel: 6, pityCount: 0 });
  pityInfo.textContent = `装备强化 V2 · 当前 +${summary.currentLevel} · 成功率 ${summary.effectiveRatePercent}% · 保底 ${summary.pityCount}/${summary.pityMax}`;
  root.appendChild(pityInfo);

  const enhanceRow = doc.createElement("div");
  enhanceRow.className = "wydm-list-row";
  const enhSlotInput = doc.createElement("input");
  enhSlotInput.type = "number";
  enhSlotInput.className = "wydm-input";
  enhSlotInput.value = "0";
  const enhBtn = doc.createElement("button");
  enhBtn.type = "button";
  enhBtn.className = "wydm-secondary-btn";
  enhBtn.textContent = "强化背包格";
  enhBtn.addEventListener("click", () => {
    seq += 1;
    bridge?.enhanceEquip?.(Number(enhSlotInput.value) || 0, true, `mob-enh-${Date.now()}-${seq}`);
  });
  enhanceRow.appendChild(enhSlotInput);
  enhanceRow.appendChild(enhBtn);
  root.appendChild(enhanceRow);

  const transferStatus = doc.createElement("div");
  transferStatus.className = "wydm-list-row";
  transferStatus.textContent = "属性转移 · 同部位装备安全继承强化等级";
  root.appendChild(transferStatus);

  const transferBtn = doc.createElement("button");
  transferBtn.type = "button";
  transferBtn.className = "wydm-secondary-btn";
  transferBtn.textContent = "执行属性转移 (0 → 1, 材料 2)";
  transferBtn.addEventListener("click", () => {
    const check = validateTransferPairing({
      sourceSlot: 0,
      sourcePart: "weapon",
      targetSlot: 1,
      targetPart: "weapon",
      materialSlot: 2,
      sourceGrade: 1,
      targetGrade: 2,
    });
    if (!check.valid) {
      transferStatus.textContent = `转移校验失败: ${check.reason}`;
      return;
    }
    seq += 1;
    bridge?.transferEquip?.(0, 1, 2, `mob-xfr-${Date.now()}-${seq}`);
    transferStatus.textContent = "已发送属性转移请求";
  });
  root.appendChild(transferBtn);

  return {
    id: "enhance",
    title: "强化与属性转移",
    root,
    render() {},
    dispose() {
      root.remove();
    },
  };
}

function createSeasonArenaDrawer({ rootDocument, bridge }) {
  const doc = rootDocument;
  const root = doc.createElement("div");
  root.className = "wydm-drawer-section";
  root.setAttribute("data-drawer-content", "season");

  const seasonSummary = doc.createElement("div");
  seasonSummary.className = "wydm-list-row";
  const prog = parseSeasonProgress({ seasonId: 1, points: 0, tier: 1, premiumUnlocked: false });
  const t1 = evaluateTierClaimState(prog, 1, false);
  seasonSummary.textContent = `赛季通行证 S${prog.seasonId} · 等级 ${prog.tier} · T1 ${t1.canClaim ? "可领取" : "未解锁"}`;
  root.appendChild(seasonSummary);

  const seasonBtns = doc.createElement("div");
  seasonBtns.className = "wydm-list-row";
  const syncBtn = doc.createElement("button");
  syncBtn.type = "button";
  syncBtn.className = "wydm-secondary-btn";
  syncBtn.textContent = "刷新赛季";
  syncBtn.addEventListener("click", () => bridge?.sendSeasonProgressReq?.());
  const claimBtn = doc.createElement("button");
  claimBtn.type = "button";
  claimBtn.className = "wydm-secondary-btn";
  claimBtn.textContent = "领取 T1 奖励";
  claimBtn.addEventListener("click", () => bridge?.sendSeasonClaim?.(1, 1, false));
  seasonBtns.appendChild(syncBtn);
  seasonBtns.appendChild(claimBtn);
  root.appendChild(seasonBtns);

  const arenaRow = doc.createElement("div");
  arenaRow.className = "wydm-list-row";
  const arenaLabel = doc.createElement("span");
  arenaLabel.textContent = "皇家竞技场";
  const joinBtn = doc.createElement("button");
  joinBtn.type = "button";
  joinBtn.className = "wydm-secondary-btn";
  joinBtn.textContent = "报名匹配";
  joinBtn.addEventListener("click", () => bridge?.sendRoyalArenaQueue?.(0));
  arenaRow.appendChild(arenaLabel);
  arenaRow.appendChild(joinBtn);
  root.appendChild(arenaRow);

  const huntRow = doc.createElement("div");
  huntRow.className = "wydm-list-row";
  const huntLabel = doc.createElement("span");
  huntLabel.textContent = "自动挂机配置";
  const huntBtn = doc.createElement("button");
  huntBtn.type = "button";
  huntBtn.className = "wydm-secondary-btn";
  huntBtn.textContent = "开启智能挂机";
  huntBtn.addEventListener("click", () => {
    const clamped = clampAutoHuntConfig({
      enabled: true,
      hpThresholdPct: 60,
      mpThresholdPct: 35,
      searchRadius: 10,
      autoUseSkill: true,
    });
    bridge?.setAutoHuntConfig?.({
      enabled: Boolean(clamped.enabled),
      hpPct: clamped.hpThresholdPct,
      mpPct: clamped.mpThresholdPct,
      radius: clamped.searchRadius,
      intervalMs: clamped.attackIntervalMs,
      potionCooldownMs: clamped.potionCooldownMs,
      autoUseSkill: Boolean(clamped.autoUseSkill),
    });
  });
  huntRow.appendChild(huntLabel);
  huntRow.appendChild(huntBtn);
  root.appendChild(huntRow);

  return {
    id: "season",
    title: "通行证 · 竞技场 · 挂机",
    root,
    render() {},
    dispose() {
      root.remove();
    },
  };
}

export function createDrawerHost({
  rootDocument,
  targetWindow = globalThis.window,
  bridge,
  fetchImpl = globalThis.fetch,
  onTogglePowerSave = null,
  onSwitchUiMode = null,
} = {}) {
  const doc = rootDocument;
  const backdrop = doc.createElement("div");
  backdrop.className = "wydm-drawer-backdrop";
  backdrop.setAttribute("data-drawer-host", "1");
  backdrop.hidden = true;

  const panel = doc.createElement("div");
  panel.className = "wydm-drawer-panel";
  stopEventBleed(panel);

  const header = doc.createElement("div");
  header.className = "wydm-drawer-header";
  const titleEl = doc.createElement("div");
  titleEl.className = "wydm-drawer-title";
  const closeBtn = doc.createElement("button");
  closeBtn.type = "button";
  closeBtn.className = "wydm-secondary-btn";
  closeBtn.textContent = "关闭";
  closeBtn.setAttribute("data-action", "close-drawer");
  header.appendChild(titleEl);
  header.appendChild(closeBtn);
  panel.appendChild(header);

  const body = doc.createElement("div");
  body.className = "wydm-drawer-body";
  panel.appendChild(body);
  backdrop.appendChild(panel);

  const drawers = new Map();
  const list = [
    createCharacterDrawer({ rootDocument: doc, bridge }),
    createInventoryDrawer({ rootDocument: doc, bridge }),
    createSkillsDrawer({ rootDocument: doc, bridge }),
    createNpcShopDrawer({ rootDocument: doc, bridge }),
    createEnhanceTransferDrawer({ rootDocument: doc, bridge }),
    createSeasonArenaDrawer({ rootDocument: doc, bridge }),
    createLiveOpsDrawer({ rootDocument: doc, bridge, fetchImpl }),
    createSettingsDrawer({
      rootDocument: doc,
      targetWindow,
      bridge,
      onTogglePowerSave,
      onSwitchUiMode,
    }),
  ];
  for (const d of list) {
    d.root.hidden = true;
    drawers.set(d.id, d);
    body.appendChild(d.root);
  }

  let activeId = null;
  let lastShopOpen = false;
  let lastSnapshot = null;

  function close() {
    if (activeId && drawers.has(activeId)) {
      drawers.get(activeId).root.hidden = true;
    }
    activeId = null;
    backdrop.hidden = true;
  }

  function open(rawId) {
    const id = rawId === "mail" ? "liveops" : rawId;
    if (!drawers.has(id)) return false;
    if (activeId && activeId !== id && drawers.has(activeId)) {
      drawers.get(activeId).root.hidden = true;
    }
    activeId = id;
    const active = drawers.get(id);
    active.root.hidden = false;
    titleEl.textContent = active.title;
    backdrop.hidden = false;
    if (id === "liveops") {
      if (rawId === "mail") {
        active.selectTab?.("mail");
      } else {
        active.refreshFeed?.();
        bridge?.sendMailAction?.(0, 0);
      }
    }
    if (lastSnapshot) active.render?.(lastSnapshot);
    return true;
  }

  closeBtn.addEventListener("click", close);
  backdrop.addEventListener("click", (ev) => {
    if (ev.target === backdrop) close();
  });

  function render(snapshot) {
    lastSnapshot = snapshot;
    const shopOpen = Boolean(snapshot?.npcDialog?.open);
    if (shopOpen && !lastShopOpen) {
      open("shop");
    }
    lastShopOpen = shopOpen;
    if (activeId && drawers.has(activeId)) {
      drawers.get(activeId).render?.(snapshot);
    }
  }

  return {
    root: backdrop,
    open,
    close,
    isOpen: () => activeId !== null,
    getActiveDrawer: () => activeId,
    render,
    dispose() {
      for (const d of drawers.values()) d.dispose?.();
      backdrop.remove();
    },
  };
}
