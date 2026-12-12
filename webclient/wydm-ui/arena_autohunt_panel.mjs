import { t } from "./i18n.mjs";

const WM_KEYDOWN = 0x0100;
const WM_KEYUP = 0x0101;

export const QUICK_SHORTCUTS = Object.freeze([
  { id: "inventory", vk: 0x49, i18nKey: "shortcut.inventory" }, // 'I'
  { id: "character", vk: 0x43, i18nKey: "shortcut.character" }, // 'C'
  { id: "guild", vk: 0x47, i18nKey: "shortcut.guild" }, // 'G'
]);

function clampInt(value, min, max, fallback = min) {
  const n = Number.parseInt(String(value), 10);
  if (!Number.isFinite(n)) return fallback;
  return Math.max(min, Math.min(max, n));
}

export function clampAutoHuntConfig(cfg = {}) {
  return {
    enabled: cfg.enabled ? 1 : 0,
    hpThresholdPct: clampInt(cfg.hpThresholdPct, 0, 95, 60),
    mpThresholdPct: clampInt(cfg.mpThresholdPct, 0, 95, 35),
    searchRadius: clampInt(cfg.searchRadius, 1, 12, 8),
    attackIntervalMs: clampInt(cfg.attackIntervalMs, 600, 60000, 800),
    potionCooldownMs: clampInt(cfg.potionCooldownMs, 1000, 60000, 2000),
    autoUseSkill: cfg.autoUseSkill ? 1 : 0,
  };
}

function readWasmJson(M, fnName) {
  if (!M || typeof M[fnName] !== "function") return null;
  try {
    const raw = M[fnName]();
    let jsonStr = "";
    if (typeof raw === "string") {
      jsonStr = raw;
    } else if (typeof raw === "number" && raw > 0 && typeof M.UTF8ToString === "function") {
      jsonStr = M.UTF8ToString(raw >>> 0);
    }
    if (!jsonStr) return null;
    return JSON.parse(jsonStr);
  } catch {
    return null;
  }
}

export function createArenaAutoHuntPanel({
  doc = globalThis.document,
  getModule = () => globalThis.Module,
  getLocale = () => "en",
  onStatus = () => {},
} = {}) {
  let arenaState = {
    received: false,
    state: 0,
    team: 255,
    queueCount: 0,
    winnerTeam: -1,
    teamAScore: 0,
    teamBScore: 0,
    mvpPlayerId: 0,
    matchId: 0,
  };

  let huntState = clampAutoHuntConfig({
    enabled: false,
    hpThresholdPct: 60,
    mpThresholdPct: 35,
    searchRadius: 8,
    attackIntervalMs: 800,
    potionCooldownMs: 2000,
    autoUseSkill: true,
  });

  let statusText = "";
  let statusTone = "info";

  const root = doc.createElement("section");
  root.className = "wydm-panel wydm-arena-panel";
  root.setAttribute("data-panel-id", "arena");

  const heading = doc.createElement("h3");
  heading.className = "wydm-section-title";
  root.appendChild(heading);

  const grid = doc.createElement("div");
  grid.className = "wydm-two-col";

  // Royal Arena Card
  const arenaCard = doc.createElement("div");
  arenaCard.className = "wydm-card";
  const arenaTitle = doc.createElement("div");
  arenaTitle.className = "wydm-card-title";
  const arenaMeta = doc.createElement("div");
  arenaMeta.className = "wydm-arena-meta";
  const arenaStateBadge = doc.createElement("span");
  arenaStateBadge.className = "wydm-badge is-gold";
  arenaStateBadge.setAttribute("data-testid", "arena-state-badge");
  const arenaQueueBadge = doc.createElement("span");
  arenaQueueBadge.className = "wydm-badge is-neutral";
  arenaQueueBadge.setAttribute("data-testid", "arena-queue-badge");
  const arenaTeamBadge = doc.createElement("span");
  arenaTeamBadge.className = "wydm-badge is-neutral";
  arenaTeamBadge.setAttribute("data-testid", "arena-team-badge");
  const arenaScoreLine = doc.createElement("div");
  arenaScoreLine.className = "wydm-arena-score";
  arenaScoreLine.setAttribute("data-testid", "arena-score-line");
  arenaMeta.appendChild(arenaStateBadge);
  arenaMeta.appendChild(arenaQueueBadge);
  arenaMeta.appendChild(arenaTeamBadge);

  const arenaBtns = doc.createElement("div");
  arenaBtns.className = "wydm-actions";
  const joinBtn = doc.createElement("button");
  joinBtn.type = "button";
  joinBtn.className = "wydm-btn wydm-btn-primary wydm-btn-sm";
  joinBtn.setAttribute("data-testid", "arena-join-btn");
  const leaveBtn = doc.createElement("button");
  leaveBtn.type = "button";
  leaveBtn.className = "wydm-btn wydm-btn-danger wydm-btn-sm";
  leaveBtn.setAttribute("data-testid", "arena-leave-btn");
  const refreshBtn = doc.createElement("button");
  refreshBtn.type = "button";
  refreshBtn.className = "wydm-btn wydm-btn-secondary wydm-btn-sm";
  refreshBtn.setAttribute("data-testid", "arena-refresh-btn");
  arenaBtns.appendChild(joinBtn);
  arenaBtns.appendChild(leaveBtn);
  arenaBtns.appendChild(refreshBtn);

  arenaCard.appendChild(arenaTitle);
  arenaCard.appendChild(arenaMeta);
  arenaCard.appendChild(arenaScoreLine);
  arenaCard.appendChild(arenaBtns);

  // Quick Drawer Card inside left column
  const shortcutCard = doc.createElement("div");
  shortcutCard.className = "wydm-card";
  const shortcutTitle = doc.createElement("div");
  shortcutTitle.className = "wydm-card-title";
  const shortcutRow = doc.createElement("div");
  shortcutRow.className = "wydm-actions";
  const shortcutButtons = [];
  for (const sc of QUICK_SHORTCUTS) {
    const btn = doc.createElement("button");
    btn.type = "button";
    btn.className = "wydm-btn wydm-btn-secondary wydm-btn-sm";
    btn.setAttribute("data-testid", `shortcut-${sc.id}`);
    btn.addEventListener("click", () => triggerQuickShortcut(sc.id));
    shortcutButtons.push({ sc, btn });
    shortcutRow.appendChild(btn);
  }
  shortcutCard.appendChild(shortcutTitle);
  shortcutCard.appendChild(shortcutRow);

  const leftCol = doc.createElement("div");
  leftCol.className = "wydm-stack";
  leftCol.appendChild(arenaCard);
  leftCol.appendChild(shortcutCard);

  // Auto-Hunt Card
  const huntCard = doc.createElement("div");
  huntCard.className = "wydm-card";
  const huntTitle = doc.createElement("div");
  huntTitle.className = "wydm-card-title";

  const enabledLabel = doc.createElement("label");
  enabledLabel.className = "wydm-checkbox";
  const enabledInput = doc.createElement("input");
  enabledInput.type = "checkbox";
  enabledInput.setAttribute("data-testid", "autohunt-enabled-toggle");
  const enabledText = doc.createElement("span");
  enabledLabel.appendChild(enabledInput);
  enabledLabel.appendChild(enabledText);

  const hpField = doc.createElement("label");
  hpField.className = "wydm-field";
  const hpLabel = doc.createElement("span");
  const hpSlider = doc.createElement("input");
  hpSlider.type = "range";
  hpSlider.min = "0";
  hpSlider.max = "95";
  hpSlider.step = "5";
  hpSlider.setAttribute("data-testid", "autohunt-hp-slider");
  hpField.appendChild(hpLabel);
  hpField.appendChild(hpSlider);

  const mpField = doc.createElement("label");
  mpField.className = "wydm-field";
  const mpLabel = doc.createElement("span");
  const mpSlider = doc.createElement("input");
  mpSlider.type = "range";
  mpSlider.min = "0";
  mpSlider.max = "95";
  mpSlider.step = "5";
  mpSlider.setAttribute("data-testid", "autohunt-mp-slider");
  mpField.appendChild(mpLabel);
  mpField.appendChild(mpSlider);

  const radiusField = doc.createElement("label");
  radiusField.className = "wydm-field";
  const radiusLabel = doc.createElement("span");
  const radiusSlider = doc.createElement("input");
  radiusSlider.type = "range";
  radiusSlider.min = "1";
  radiusSlider.max = "12";
  radiusSlider.step = "1";
  radiusSlider.setAttribute("data-testid", "autohunt-radius-slider");
  radiusField.appendChild(radiusLabel);
  radiusField.appendChild(radiusSlider);

  const timingGrid = doc.createElement("div");
  timingGrid.className = "wydm-form-grid is-compact";

  const intervalField = doc.createElement("label");
  intervalField.className = "wydm-field";
  const intervalLabel = doc.createElement("span");
  const intervalInput = doc.createElement("input");
  intervalInput.type = "number";
  intervalInput.min = "600";
  intervalInput.max = "60000";
  intervalInput.step = "50";
  intervalInput.setAttribute("data-testid", "autohunt-interval-input");
  intervalField.appendChild(intervalLabel);
  intervalField.appendChild(intervalInput);

  const potCdField = doc.createElement("label");
  potCdField.className = "wydm-field";
  const potCdLabel = doc.createElement("span");
  const potCdInput = doc.createElement("input");
  potCdInput.type = "number";
  potCdInput.min = "1000";
  potCdInput.max = "60000";
  potCdInput.step = "100";
  potCdInput.setAttribute("data-testid", "autohunt-potion-cd-input");
  potCdField.appendChild(potCdLabel);
  potCdField.appendChild(potCdInput);

  timingGrid.appendChild(intervalField);
  timingGrid.appendChild(potCdField);

  const autoSkillLabel = doc.createElement("label");
  autoSkillLabel.className = "wydm-checkbox";
  const autoSkillInput = doc.createElement("input");
  autoSkillInput.type = "checkbox";
  autoSkillInput.setAttribute("data-testid", "autohunt-skill-toggle");
  const autoSkillText = doc.createElement("span");
  autoSkillLabel.appendChild(autoSkillInput);
  autoSkillLabel.appendChild(autoSkillText);

  const applyHuntBtn = doc.createElement("button");
  applyHuntBtn.type = "button";
  applyHuntBtn.className = "wydm-btn wydm-btn-primary wydm-btn-sm";
  applyHuntBtn.setAttribute("data-testid", "autohunt-apply-btn");

  huntCard.appendChild(huntTitle);
  huntCard.appendChild(enabledLabel);
  huntCard.appendChild(hpField);
  huntCard.appendChild(mpField);
  huntCard.appendChild(radiusField);
  huntCard.appendChild(timingGrid);
  huntCard.appendChild(autoSkillLabel);
  huntCard.appendChild(applyHuntBtn);

  grid.appendChild(leftCol);
  grid.appendChild(huntCard);
  root.appendChild(grid);

  const statusLine = doc.createElement("div");
  statusLine.className = "wydm-status";
  statusLine.setAttribute("data-testid", "arena-autohunt-status");
  root.appendChild(statusLine);

  function render() {
    const loc = getLocale();
    heading.textContent = t(loc, "arena.title");
    arenaTitle.textContent = t(loc, "arena.sectionArena");
    huntTitle.textContent = t(loc, "arena.sectionHunt");
    shortcutTitle.textContent = t(loc, "arena.sectionShortcuts");

    const stateKey = `arena.state.${arenaState.state}`;
    arenaStateBadge.textContent = t(loc, stateKey);
    arenaQueueBadge.textContent = t(loc, "arena.queueCount", { count: arenaState.queueCount });
    const teamKey = arenaState.team === 0 || arenaState.team === 1 ? `arena.team.${arenaState.team}` : "arena.team.255";
    arenaTeamBadge.textContent = `${t(loc, "arena.teamLabel")}: ${t(loc, teamKey)}`;
    const matchText = arenaState.matchId > 0 ? `${t(loc, "arena.matchLabel", { id: arenaState.matchId })} · ` : "";
    arenaScoreLine.textContent = `${matchText}${t(loc, "arena.scoreLabel", {
      a: arenaState.teamAScore,
      b: arenaState.teamBScore,
    })}`;

    joinBtn.textContent = t(loc, "arena.join");
    leaveBtn.textContent = t(loc, "arena.leave");
    refreshBtn.textContent = t(loc, "arena.refresh");

    enabledText.textContent = t(loc, "hunt.enabled");
    enabledInput.checked = huntState.enabled === 1;
    hpLabel.textContent = t(loc, "hunt.hpThreshold", { value: huntState.hpThresholdPct });
    hpSlider.value = String(huntState.hpThresholdPct);
    mpLabel.textContent = t(loc, "hunt.mpThreshold", { value: huntState.mpThresholdPct });
    mpSlider.value = String(huntState.mpThresholdPct);
    radiusLabel.textContent = t(loc, "hunt.searchRadius", { value: huntState.searchRadius });
    radiusSlider.value = String(huntState.searchRadius);
    intervalLabel.textContent = t(loc, "hunt.attackInterval");
    intervalInput.value = String(huntState.attackIntervalMs);
    potCdLabel.textContent = t(loc, "hunt.potionCooldown");
    potCdInput.value = String(huntState.potionCooldownMs);
    autoSkillText.textContent = t(loc, "hunt.autoUseSkill");
    autoSkillInput.checked = huntState.autoUseSkill === 1;
    applyHuntBtn.textContent = t(loc, "hunt.apply");

    for (const { sc, btn } of shortcutButtons) {
      btn.textContent = t(loc, sc.i18nKey);
    }

    statusLine.textContent = statusText;
    statusLine.className = `wydm-status is-${statusTone}`;
  }

  function refresh() {
    const M = getModule();
    const arenaJson = readWasmJson(M, "_wyd_get_royal_arena_json");
    if (arenaJson) {
      arenaState = {
        received: Boolean(arenaJson.received),
        state: Number(arenaJson.state) || 0,
        team: arenaJson.team === undefined ? 255 : Number(arenaJson.team),
        queueCount: Number(arenaJson.queueCount) || 0,
        winnerTeam: arenaJson.winnerTeam === undefined ? -1 : Number(arenaJson.winnerTeam),
        teamAScore: Number(arenaJson.teamAScore) || 0,
        teamBScore: Number(arenaJson.teamBScore) || 0,
        mvpPlayerId: Number(arenaJson.mvpPlayerId) || 0,
        matchId: Number(arenaJson.matchId) || 0,
      };
    }
    const huntJson = readWasmJson(M, "_wyd_get_autohunt_json");
    if (huntJson && huntJson.received) {
      huntState = clampAutoHuntConfig(huntJson);
    }
    render();
  }

  function sendArenaAction(action) {
    if (!Number.isInteger(action) || action < 0 || action > 2) return false;
    const M = getModule();
    let sent = false;
    if (M && typeof M._wyd_send_royal_arena_queue === "function") {
      sent = M._wyd_send_royal_arena_queue(action) !== 0;
    }
    const loc = getLocale();
    if (sent) {
      statusTone = "ok";
      statusText = t(loc, "arena.actionSent");
    } else {
      statusTone = "warn";
      statusText = t(loc, "app.commandFailed");
    }
    onStatus(statusText, statusTone);
    refresh();
    return sent;
  }

  function saveAutoHuntConfig(overrides = {}) {
    huntState = clampAutoHuntConfig({ ...huntState, ...overrides });
    const M = getModule();
    let sent = false;
    if (M && typeof M._wyd_send_autohunt_config === "function") {
      sent =
        M._wyd_send_autohunt_config(
          huntState.enabled,
          huntState.hpThresholdPct,
          huntState.mpThresholdPct,
          huntState.searchRadius,
          huntState.attackIntervalMs,
          huntState.potionCooldownMs,
          huntState.autoUseSkill
        ) !== 0;
    }
    const loc = getLocale();
    if (sent) {
      statusTone = "ok";
      statusText = t(loc, "hunt.savedStatus", {
        radius: huntState.searchRadius,
        interval: huntState.attackIntervalMs,
      });
    } else {
      statusTone = "warn";
      statusText = t(loc, "app.commandFailed");
    }
    onStatus(statusText, statusTone);
    render();
    return sent;
  }

  function triggerQuickShortcut(shortcutId) {
    const entry = QUICK_SHORTCUTS.find((s) => s.id === shortcutId);
    if (!entry) return false;
    const M = getModule();
    let dispatched = false;
    if (M && typeof M._wyd_key_event === "function") {
      M._wyd_key_event(WM_KEYDOWN, entry.vk >>> 0, 0);
      M._wyd_key_event(WM_KEYUP, entry.vk >>> 0, 0);
      dispatched = true;
    } else if (M && typeof M._wyd_dinput_key_event === "function") {
      M._wyd_dinput_key_event(WM_KEYDOWN, entry.vk >>> 0);
      M._wyd_dinput_key_event(WM_KEYUP, entry.vk >>> 0);
      dispatched = true;
    }
    const loc = getLocale();
    statusTone = dispatched ? "ok" : "warn";
    statusText = dispatched
      ? t(loc, "shortcut.sent", { name: t(loc, entry.i18nKey) })
      : t(loc, "app.offlineNotice");
    onStatus(statusText, statusTone);
    render();
    return dispatched;
  }

  joinBtn.addEventListener("click", () => sendArenaAction(0));
  leaveBtn.addEventListener("click", () => sendArenaAction(1));
  refreshBtn.addEventListener("click", () => sendArenaAction(2));

  enabledInput.addEventListener("change", () => {
    huntState.enabled = enabledInput.checked ? 1 : 0;
    render();
  });
  hpSlider.addEventListener("input", () => {
    huntState.hpThresholdPct = clampInt(hpSlider.value, 0, 95, huntState.hpThresholdPct);
    render();
  });
  mpSlider.addEventListener("input", () => {
    huntState.mpThresholdPct = clampInt(mpSlider.value, 0, 95, huntState.mpThresholdPct);
    render();
  });
  radiusSlider.addEventListener("input", () => {
    huntState.searchRadius = clampInt(radiusSlider.value, 1, 12, huntState.searchRadius);
    render();
  });
  intervalInput.addEventListener("input", () => {
    huntState.attackIntervalMs = clampInt(intervalInput.value, 600, 60000, huntState.attackIntervalMs);
  });
  potCdInput.addEventListener("input", () => {
    huntState.potionCooldownMs = clampInt(potCdInput.value, 1000, 60000, huntState.potionCooldownMs);
  });
  autoSkillInput.addEventListener("change", () => {
    huntState.autoUseSkill = autoSkillInput.checked ? 1 : 0;
    render();
  });
  applyHuntBtn.addEventListener("click", () =>
    saveAutoHuntConfig({
      enabled: enabledInput.checked,
      hpThresholdPct: hpSlider.value,
      mpThresholdPct: mpSlider.value,
      searchRadius: radiusSlider.value,
      attackIntervalMs: intervalInput.value,
      potionCooldownMs: potCdInput.value,
      autoUseSkill: autoSkillInput.checked,
    })
  );

  refresh();

  return {
    id: "arena",
    element: root,
    getState: () => ({ arena: { ...arenaState }, autoHunt: { ...huntState } }),
    refresh,
    sendArenaAction,
    saveAutoHuntConfig,
    triggerQuickShortcut,
    renderLocale: render,
  };
}
