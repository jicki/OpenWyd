import { createJoystick360 } from "../input/joystick_360.mjs";

const CLASS_NAMES_ZH = ["圣骑士", "魔导师", "驯兽师", "猎手", "战神"];
const ZONE_NAMES_ZH = {
  Armia: "阿米亚城",
  Azran: "阿兹兰",
  Erion: "艾里翁",
  Noatun: "诺阿顿",
  Nippleheim: "尼福尔海姆",
  Field: "野外",
};

function stopCanvasBleed(el) {
  for (const type of ["pointerdown", "pointerup", "mousedown", "mouseup", "touchstart", "touchend", "click"]) {
    el.addEventListener(type, (ev) => {
      ev.stopPropagation?.();
    });
  }
}

export function runQuestTrackerAction({ bridge, quest, onOpenDrawer }) {
  if (!bridge || !quest) return "noop";
  // status: 0=InProgress, 1=Completed, 2=Claimed
  if (quest.status === 1) {
    bridge.sendQuestAction(3, quest.questId, 0);
    return "claim";
  }
  if (quest.warpAllowed && quest.targetX > 0 && quest.targetY > 0) {
    const snap = bridge.getSnapshot ? bridge.getSnapshot() : null;
    const px = snap?.state?.player?.x || 0;
    const py = snap?.state?.player?.y || 0;
    const dist = Math.hypot(quest.targetX - px, quest.targetY - py);
    if (dist > 60) {
      bridge.sendQuestAction(4, quest.questId, 0);
      return "warp";
    }
  }
  if (quest.objectiveType === 0 || quest.objectiveType === 2) {
    // talk_npc or learn_skill
    if (quest.targetX > 0 && quest.targetY > 0) {
      bridge.moveTo(quest.targetX, quest.targetY);
    }
    bridge.interactNpc(0);
    bridge.sendQuestAction(2, quest.questId, 0);
    return "talk";
  }
  if (quest.objectiveType === 1) {
    // kill_mob
    if (quest.targetX > 0 && quest.targetY > 0) {
      bridge.moveTo(quest.targetX, quest.targetY);
    }
    bridge.setAutoHuntConfig({ enabled: true, hpPct: 50, mpPct: 30, radius: 12, autoUseSkill: true });
    return "hunt";
  }
  if (quest.objectiveType === 3 || quest.objectiveType === 6) {
    onOpenDrawer?.("enhance");
    return "drawer";
  }
  if (quest.objectiveType === 4) {
    bridge.setAutoHuntConfig({ enabled: true, hpPct: 50, mpPct: 30, radius: 12, autoUseSkill: true });
    return "autohunt";
  }
  if (quest.targetX > 0 && quest.targetY > 0) {
    bridge.moveTo(quest.targetX, quest.targetY);
    return "move";
  }
  return "noop";
}

export function createFieldHud({
  rootDocument,
  bridge,
  onOpenDrawer,
  onTogglePowerSave,
  fetchImpl = globalThis.fetch,
  feedPollMs = 30000,
} = {}) {
  const doc = rootDocument;
  const root = doc.createElement("div");
  root.className = "wydm-field-hud";
  root.setAttribute("data-scene-hud", "field");

  // Top-left player card
  const playerCard = doc.createElement("div");
  playerCard.className = "wydm-hud-card wydm-player-card";
  stopCanvasBleed(playerCard);
  const avatarEl = doc.createElement("div");
  avatarEl.className = "wydm-avatar";
  avatarEl.textContent = "战";
  const playerMeta = doc.createElement("div");
  playerMeta.className = "wydm-player-meta";
  const nameRow = doc.createElement("div");
  nameRow.className = "wydm-player-name";
  const hpBar = doc.createElement("div");
  hpBar.className = "wydm-bar wydm-bar-hp";
  const hpFill = doc.createElement("div");
  hpFill.className = "wydm-bar-fill";
  const hpText = doc.createElement("span");
  hpText.className = "wydm-bar-text";
  hpBar.appendChild(hpFill);
  hpBar.appendChild(hpText);

  const mpBar = doc.createElement("div");
  mpBar.className = "wydm-bar wydm-bar-mp";
  const mpFill = doc.createElement("div");
  mpFill.className = "wydm-bar-fill";
  const mpText = doc.createElement("span");
  mpText.className = "wydm-bar-text";
  mpBar.appendChild(mpFill);
  mpBar.appendChild(mpText);

  const expBar = doc.createElement("div");
  expBar.className = "wydm-bar wydm-bar-exp";
  const expFill = doc.createElement("div");
  expFill.className = "wydm-bar-fill";
  expBar.appendChild(expFill);

  const buffRow = doc.createElement("div");
  buffRow.className = "wydm-buff-row";

  playerMeta.appendChild(nameRow);
  playerMeta.appendChild(hpBar);
  playerMeta.appendChild(mpBar);
  playerMeta.appendChild(expBar);
  playerMeta.appendChild(buffRow);
  playerCard.appendChild(avatarEl);
  playerCard.appendChild(playerMeta);
  playerCard.addEventListener("click", () => onOpenDrawer?.("character"));
  root.appendChild(playerCard);

  // Target nameplate (top-center)
  const targetCard = doc.createElement("div");
  targetCard.className = "wydm-hud-card wydm-target-card";
  targetCard.hidden = true;
  stopCanvasBleed(targetCard);
  const targetName = doc.createElement("div");
  targetName.className = "wydm-target-name";
  const targetBar = doc.createElement("div");
  targetBar.className = "wydm-bar wydm-bar-hp";
  const targetFill = doc.createElement("div");
  targetFill.className = "wydm-bar-fill";
  targetBar.appendChild(targetFill);
  targetCard.appendChild(targetName);
  targetCard.appendChild(targetBar);
  root.appendChild(targetCard);

  // Top-center live-ops marquee bar (hidden when no announcements exist)
  const marqueeBar = doc.createElement("div");
  marqueeBar.className = "wydm-hud-card wydm-marquee-bar";
  marqueeBar.setAttribute("data-role", "liveops-marquee");
  marqueeBar.hidden = true;
  stopCanvasBleed(marqueeBar);
  const marqueeText = doc.createElement("span");
  marqueeText.className = "wydm-marquee-text";
  marqueeBar.appendChild(marqueeText);
  marqueeBar.addEventListener("click", () => onOpenDrawer?.("liveops"));
  root.appendChild(marqueeBar);

  // Left main-quest tracker card
  const questCard = doc.createElement("button");
  questCard.type = "button";
  questCard.className = "wydm-hud-card wydm-quest-card";
  questCard.setAttribute("data-action", "quest-tracker");
  stopCanvasBleed(questCard);
  const questHeader = doc.createElement("div");
  questHeader.className = "wydm-quest-header";
  questHeader.textContent = "【主线任务】";
  const questTitle = doc.createElement("div");
  questTitle.className = "wydm-quest-title";
  const questProgress = doc.createElement("div");
  questProgress.className = "wydm-quest-progress";
  questCard.appendChild(questHeader);
  questCard.appendChild(questTitle);
  questCard.appendChild(questProgress);
  let latestQuest = null;
  questCard.addEventListener("click", () => {
    runQuestTrackerAction({ bridge, quest: latestQuest, onOpenDrawer });
  });
  root.appendChild(questCard);

  // Top-right minimap / coords / quick menu
  const topRight = doc.createElement("div");
  topRight.className = "wydm-top-right";
  stopCanvasBleed(topRight);

  const minimapCard = doc.createElement("div");
  minimapCard.className = "wydm-hud-card wydm-minimap-card";
  const zoneEl = doc.createElement("div");
  zoneEl.className = "wydm-zone-name";
  const coordsEl = doc.createElement("div");
  coordsEl.className = "wydm-coords";
  minimapCard.appendChild(zoneEl);
  minimapCard.appendChild(coordsEl);
  topRight.appendChild(minimapCard);

  const quickBar = doc.createElement("div");
  quickBar.className = "wydm-quick-bar";
  const quickButtons = [
    ["bag", "背包", "inventory"],
    ["skills", "技能", "skills"],
    ["enhance", "强化", "enhance"],
    ["mail", "邮件", "mail"],
    ["liveops", "活动", "liveops"],
    ["season", "赛季", "season"],
    ["powersave", "省电", null],
    ["menu", "设置", "settings"],
  ];
  let mailBadgeEl = null;
  for (const [id, label, drawerName] of quickButtons) {
    const btn = doc.createElement("button");
    btn.type = "button";
    btn.className = "wydm-mini-btn";
    btn.setAttribute("data-action", id === "menu" ? "open-drawer-menu" : `open-drawer-${id}`);
    if (id === "mail") {
      const labelSpan = doc.createElement("span");
      labelSpan.textContent = label;
      mailBadgeEl = doc.createElement("span");
      mailBadgeEl.className = "wydm-mail-badge";
      mailBadgeEl.hidden = true;
      btn.appendChild(labelSpan);
      btn.appendChild(mailBadgeEl);
    } else {
      btn.textContent = label;
    }
    stopCanvasBleed(btn);
    btn.addEventListener("click", () => {
      if (id === "powersave") {
        onTogglePowerSave?.();
      } else if (drawerName) {
        onOpenDrawer?.(drawerName);
      }
    });
    quickBar.appendChild(btn);
  }
  topRight.appendChild(quickBar);
  root.appendChild(topRight);

  // Bottom-left 360 joystick
  const joyContainer = doc.createElement("div");
  joyContainer.className = "wydm-joystick-zone";
  joyContainer.setAttribute("data-role", "joystick-360");
  stopCanvasBleed(joyContainer);
  root.appendChild(joyContainer);
  const joystick = createJoystick360({
    container: joyContainer,
    onVector: (dx, dy) => bridge.setMoveVector(dx, dy),
  });

  // Bottom-center quick potions + 2-line mini chat
  const bottomCenter = doc.createElement("div");
  bottomCenter.className = "wydm-bottom-center";
  stopCanvasBleed(bottomCenter);

  const potionBar = doc.createElement("div");
  potionBar.className = "wydm-potion-bar";
  const hpPotBtn = doc.createElement("button");
  hpPotBtn.type = "button";
  hpPotBtn.className = "wydm-pot-btn wydm-pot-hp";
  hpPotBtn.setAttribute("data-action", "potion-hp");
  stopCanvasBleed(hpPotBtn);
  hpPotBtn.addEventListener("click", () => bridge.usePotion(0));

  const mpPotBtn = doc.createElement("button");
  mpPotBtn.type = "button";
  mpPotBtn.className = "wydm-pot-btn wydm-pot-mp";
  mpPotBtn.setAttribute("data-action", "potion-mp");
  stopCanvasBleed(mpPotBtn);
  mpPotBtn.addEventListener("click", () => bridge.usePotion(1));

  const npcBtn = doc.createElement("button");
  npcBtn.type = "button";
  npcBtn.className = "wydm-pot-btn wydm-btn-npc";
  npcBtn.setAttribute("data-action", "interact-npc");
  npcBtn.textContent = "交互";
  stopCanvasBleed(npcBtn);
  npcBtn.addEventListener("click", () => bridge.interactNpc(0));

  potionBar.appendChild(hpPotBtn);
  potionBar.appendChild(mpPotBtn);
  potionBar.appendChild(npcBtn);

  const chatBox = doc.createElement("div");
  chatBox.className = "wydm-mini-chat";
  const chatLines = doc.createElement("div");
  chatLines.className = "wydm-mini-chat-lines";
  const chatForm = doc.createElement("form");
  chatForm.className = "wydm-mini-chat-form";
  const chatInput = doc.createElement("input");
  chatInput.type = "text";
  chatInput.className = "wydm-mini-chat-input";
  chatInput.placeholder = "世界频道聊天 (支持中文)...";
  let chatComposing = false;
  chatInput.addEventListener("compositionstart", () => {
    chatComposing = true;
  });
  chatInput.addEventListener("compositionend", () => {
    chatComposing = false;
  });
  chatForm.addEventListener("submit", (ev) => {
    ev.preventDefault?.();
    if (chatComposing) return;
    const text = String(chatInput.value || "").trim();
    if (!text) return;
    bridge.sendChat(0, text);
    chatInput.value = "";
  });
  const chatSend = doc.createElement("button");
  chatSend.type = "submit";
  chatSend.className = "wydm-mini-chat-send";
  chatSend.textContent = "发送";
  chatForm.appendChild(chatInput);
  chatForm.appendChild(chatSend);
  chatBox.appendChild(chatLines);
  chatBox.appendChild(chatForm);

  bottomCenter.appendChild(potionBar);
  bottomCenter.appendChild(chatBox);
  root.appendChild(bottomCenter);

  // Bottom-right skill wheel
  const combatCluster = doc.createElement("div");
  combatCluster.className = "wydm-combat-cluster";
  stopCanvasBleed(combatCluster);

  const topCombatRow = doc.createElement("div");
  topCombatRow.className = "wydm-combat-utility";
  const presetBtns = [0, 1, 2].map((idx) => {
    const b = doc.createElement("button");
    b.type = "button";
    b.className = "wydm-pill-btn";
    b.setAttribute("data-action", `preset-${idx}`);
    b.textContent = `P${idx + 1}`;
    stopCanvasBleed(b);
    b.addEventListener("click", () => bridge.setSkillPreset(1, idx));
    topCombatRow.appendChild(b);
    return b;
  });

  const autoBtn = doc.createElement("button");
  autoBtn.type = "button";
  autoBtn.className = "wydm-pill-btn wydm-auto-btn";
  autoBtn.setAttribute("data-action", "toggle-autohunt");
  autoBtn.textContent = "自动";
  stopCanvasBleed(autoBtn);
  let autoEnabled = false;
  autoBtn.addEventListener("click", () => {
    autoEnabled = !autoEnabled;
    bridge.setAutoHuntConfig({ enabled: autoEnabled, hpPct: 50, mpPct: 30, radius: 12, autoUseSkill: true });
  });
  topCombatRow.appendChild(autoBtn);

  const lockBtn = doc.createElement("button");
  lockBtn.type = "button";
  lockBtn.className = "wydm-pill-btn";
  lockBtn.setAttribute("data-action", "lock-target");
  lockBtn.textContent = "锁敌";
  stopCanvasBleed(lockBtn);
  lockBtn.addEventListener("click", () => bridge.lockTarget(0, true));
  topCombatRow.appendChild(lockBtn);
  combatCluster.appendChild(topCombatRow);

  const skillWheel = doc.createElement("div");
  skillWheel.className = "wydm-skill-wheel";
  const skillButtons = [];
  for (let i = 0; i < 6; i++) {
    const sb = doc.createElement("button");
    sb.type = "button";
    sb.className = `wydm-skill-btn wydm-skill-slot-${i}`;
    sb.setAttribute("data-action", `cast-skill-${i}`);
    sb.textContent = `S${i + 1}`;
    stopCanvasBleed(sb);
    sb.addEventListener("click", () => bridge.castSkill(i));
    skillWheel.appendChild(sb);
    skillButtons.push(sb);
  }

  const transBtn = doc.createElement("button");
  transBtn.type = "button";
  transBtn.className = "wydm-skill-btn wydm-transcend-btn";
  transBtn.setAttribute("data-action", "cast-transcendence");
  transBtn.textContent = "觉醒";
  stopCanvasBleed(transBtn);
  transBtn.addEventListener("click", () => bridge.castTranscendence());
  skillWheel.appendChild(transBtn);

  const attackBtn = doc.createElement("button");
  attackBtn.type = "button";
  attackBtn.className = "wydm-attack-btn";
  attackBtn.setAttribute("data-action", "basic-attack");
  attackBtn.textContent = "攻击";
  stopCanvasBleed(attackBtn);
  attackBtn.addEventListener("click", () => bridge.basicAttack());
  skillWheel.appendChild(attackBtn);

  combatCluster.appendChild(skillWheel);
  root.appendChild(combatCluster);

  function render(snapshot) {
    if (!snapshot) return;
    const st = snapshot.state || {};
    const pl = st.player || {};
    const cb = snapshot.combat || {};

    const clsIdx = Math.max(0, Math.min(4, Number(pl.classId || 0)));
    avatarEl.textContent = CLASS_NAMES_ZH[clsIdx].slice(0, 1);
    nameRow.textContent = `${pl.name || "冒险者"} Lv.${pl.level || 0} · ${CLASS_NAMES_ZH[clsIdx]}`;

    const maxHp = Math.max(1, Number(pl.maxHp || 1));
    const maxMp = Math.max(1, Number(pl.maxMp || 1));
    const hpPct = Math.max(0, Math.min(100, (Number(pl.hp || 0) / maxHp) * 100));
    const mpPct = Math.max(0, Math.min(100, (Number(pl.mp || 0) / maxMp) * 100));
    hpFill.style.width = `${hpPct.toFixed(1)}%`;
    hpText.textContent = `HP ${pl.hp || 0}/${pl.maxHp || 0}`;
    mpFill.style.width = `${mpPct.toFixed(1)}%`;
    mpText.textContent = `MP ${pl.mp || 0}/${pl.maxMp || 0}`;
    expFill.style.width = `${Math.min(100, (Number(pl.exp || 0) % 10000) / 100).toFixed(1)}%`;
    buffRow.textContent = (pl.buffs || []).length > 0 ? `状态 x${pl.buffs.length}` : `金币 ${pl.gold || 0}`;

    if (cb.lockedTarget) {
      targetCard.hidden = false;
      targetName.textContent = `${cb.lockedTarget.name || "目标"} Lv.${cb.lockedTarget.level || 0}`;
      const tMax = Math.max(1, Number(cb.lockedTarget.maxHp || 1));
      targetFill.style.width = `${Math.max(0, Math.min(100, (Number(cb.lockedTarget.hp || 0) / tMax) * 100)).toFixed(1)}%`;
    } else {
      targetCard.hidden = true;
    }

    zoneEl.textContent = ZONE_NAMES_ZH[pl.zone] || pl.zone || "阿米亚城";
    coordsEl.textContent = `(${pl.x || 0}, ${pl.y || 0})`;

    hpPotBtn.textContent = `红药 ${cb.hpPotionCount || 0}`;
    mpPotBtn.textContent = `蓝药 ${cb.mpPotionCount || 0}`;

    autoEnabled = Boolean(st.autoHunt?.enabled);
    autoBtn.classList.toggle("is-active", autoEnabled);
    autoBtn.textContent = autoEnabled ? "挂机中" : "自动";

    const activePreset = Number(cb.activePreset || 0);
    presetBtns.forEach((b, idx) => b.classList.toggle("is-active", idx === activePreset));

    const slots = cb.skillSlots || [];
    for (let i = 0; i < 6; i++) {
      const s = slots[i];
      const cdSec = s && s.cooldownMs > 0 ? Math.ceil(s.cooldownMs / 1000) : 0;
      skillButtons[i].textContent = cdSec > 0 ? `${cdSec}s` : `S${i + 1}`;
      skillButtons[i].classList.toggle("is-cooldown", cdSec > 0);
    }

    const q = snapshot.quests?.active || null;
    latestQuest = q;
    if (q) {
      questTitle.textContent = q.title || `主线任务 #${q.questId}`;
      questProgress.textContent =
        q.status === 1
          ? "已完成 · 点击领奖"
          : `进度 ${q.progress || 0}/${q.targetCount || 1} · 点击寻路`;
      questCard.classList.toggle("is-claimable", q.status === 1);
    } else {
      questTitle.textContent = "阿米亚启程";
      questProgress.textContent = "探索阿米亚城 · 自由冒险";
      questCard.classList.remove("is-claimable");
    }

    const msgs = snapshot.chat?.messages || [];
    const lastTwo = msgs.slice(-2).map((m) => m.text).join("\n");
    chatLines.textContent = lastTwo || "[系统] 欢迎来到 WYD M 中文移动版";

    if (mailBadgeEl) {
      const unread = Number(snapshot.mail?.unreadCount || 0);
      if (unread > 0) {
        mailBadgeEl.textContent = unread > 99 ? "99+" : String(unread);
        mailBadgeEl.hidden = false;
      } else {
        mailBadgeEl.textContent = "";
        mailBadgeEl.hidden = true;
      }
    }
  }

  let disposed = false;
  async function refreshLiveOpsFeed() {
    if (disposed || typeof fetchImpl !== "function") return false;
    try {
      const res = await fetchImpl("/api/liveops/feed");
      if (!res || !res.ok) return false;
      const data = await res.json();
      if (disposed || !data || typeof data !== "object") return false;
      const list = Array.isArray(data.announcements) ? data.announcements : [];
      const marquees = list.filter((a) => a && a.category === "marquee");
      const activeList = marquees.length > 0 ? marquees : list;
      const parts = activeList
        .map((a) => {
          const title = String(a?.title || "").trim();
          const body = String(a?.body || "").trim();
          if (title && body) return `【${title}】${body}`;
          return body || title;
        })
        .filter(Boolean);
      if (parts.length > 0) {
        marqueeText.textContent = parts.join("   |   ");
        marqueeBar.hidden = false;
      } else {
        marqueeText.textContent = "";
        marqueeBar.hidden = true;
      }
      return true;
    } catch {
      return false;
    }
  }

  let feedTimer = null;
  if (feedPollMs > 0 && typeof fetchImpl === "function") {
    feedTimer = setInterval(() => {
      refreshLiveOpsFeed();
    }, feedPollMs);
  }

  return {
    root,
    render,
    refreshLiveOpsFeed,
    dispose() {
      disposed = true;
      if (feedTimer !== null) {
        clearInterval(feedTimer);
        feedTimer = null;
      }
      joystick.dispose();
      root.remove();
    },
  };
}
