import { t } from "./i18n.mjs";

function parseBigIntSafe(raw) {
  try {
    if (typeof raw === "bigint") return raw;
    const str = String(raw ?? "0").trim();
    return str ? BigInt(str) : 0n;
  } catch {
    return 0n;
  }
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

export function parseSeasonProgress(raw) {
  const data = raw && typeof raw === "object" ? raw : {};
  return {
    received: Boolean(data.received),
    rxCount: Number(data.rxCount) || 0,
    seasonId: Math.max(1, Number(data.seasonId) || 1),
    points: Math.max(0, Number(data.points) || 0),
    tier: Math.max(0, Math.min(64, Number(data.tier) || 0)),
    premiumUnlocked: Boolean(data.premiumUnlocked),
    freeClaimedBitmap: parseBigIntSafe(data.freeClaimedBitmap),
    premiumClaimedBitmap: parseBigIntSafe(data.premiumClaimedBitmap),
    lastClaimResultCode: Number(data.lastClaimResultCode) || 0,
  };
}

export function evaluateTierClaimState(progress, tier, premiumTrack) {
  const safeTier = Number.parseInt(String(tier), 10);
  if (!Number.isInteger(safeTier) || safeTier < 1 || safeTier > 64) {
    return { canClaim: false, disabled: true, status: "locked" };
  }
  const bit = 1n << BigInt(safeTier - 1);
  const bitmap = premiumTrack
    ? parseBigIntSafe(progress.premiumClaimedBitmap)
    : parseBigIntSafe(progress.freeClaimedBitmap);
  if ((bitmap & bit) !== 0n) {
    return { canClaim: false, disabled: true, status: "claimed" };
  }
  if (premiumTrack && !progress.premiumUnlocked) {
    return { canClaim: false, disabled: true, status: "premium_locked" };
  }
  if (safeTier > (Number(progress.tier) || 0)) {
    return { canClaim: false, disabled: true, status: "locked" };
  }
  return { canClaim: true, disabled: false, status: "claimable" };
}

export function createSeasonPassPanel({
  doc = globalThis.document,
  getModule = () => globalThis.Module,
  getLocale = () => "en",
  onStatus = () => {},
} = {}) {
  let progress = parseSeasonProgress({ seasonId: 1, points: 0, tier: 0, premiumUnlocked: false });
  let statusText = "";
  let statusTone = "info";

  const root = doc.createElement("section");
  root.className = "wydm-panel wydm-season-panel";
  root.setAttribute("data-panel-id", "season");

  const heading = doc.createElement("h3");
  heading.className = "wydm-section-title";
  const subtitle = doc.createElement("p");
  subtitle.className = "wydm-section-subtitle";
  root.appendChild(heading);
  root.appendChild(subtitle);

  // Header bar with summary stats + refresh
  const summaryBar = doc.createElement("div");
  summaryBar.className = "wydm-season-summary";
  const seasonChip = doc.createElement("span");
  seasonChip.className = "wydm-badge is-gold";
  const tierChip = doc.createElement("span");
  tierChip.className = "wydm-badge is-neutral";
  const pointsChip = doc.createElement("span");
  pointsChip.className = "wydm-badge is-neutral";
  const premChip = doc.createElement("span");
  premChip.className = "wydm-badge";
  const refreshBtn = doc.createElement("button");
  refreshBtn.type = "button";
  refreshBtn.className = "wydm-btn wydm-btn-secondary wydm-btn-sm";
  refreshBtn.setAttribute("data-testid", "season-refresh-btn");
  summaryBar.appendChild(seasonChip);
  summaryBar.appendChild(tierChip);
  summaryBar.appendChild(pointsChip);
  summaryBar.appendChild(premChip);
  summaryBar.appendChild(refreshBtn);
  root.appendChild(summaryBar);

  // Column headers
  const tableHeader = doc.createElement("div");
  tableHeader.className = "wydm-season-row is-header";
  const hTier = doc.createElement("span");
  const hFree = doc.createElement("span");
  const hPrem = doc.createElement("span");
  tableHeader.appendChild(hTier);
  tableHeader.appendChild(hFree);
  tableHeader.appendChild(hPrem);
  root.appendChild(tableHeader);

  const listWrap = doc.createElement("div");
  listWrap.className = "wydm-season-list";
  root.appendChild(listWrap);

  const statusLine = doc.createElement("div");
  statusLine.className = "wydm-status";
  statusLine.setAttribute("data-testid", "season-status");
  root.appendChild(statusLine);

  function labelForStatus(loc, status) {
    switch (status) {
      case "claimable":
        return t(loc, "season.statusClaim");
      case "claimed":
        return t(loc, "season.statusClaimed");
      case "premium_locked":
        return t(loc, "season.statusNeedPremium");
      default:
        return t(loc, "season.statusLocked");
    }
  }

  function render() {
    const loc = getLocale();
    heading.textContent = t(loc, "season.title");
    subtitle.textContent = t(loc, "season.subtitle");
    refreshBtn.textContent = t(loc, "season.refresh");

    seasonChip.textContent = t(loc, "season.seasonLabel", { id: progress.seasonId });
    tierChip.textContent = t(loc, "season.tierLabel", { tier: progress.tier });
    pointsChip.textContent = t(loc, "season.pointsLabel", { points: progress.points });
    premChip.className = `wydm-badge ${progress.premiumUnlocked ? "is-gold" : "is-locked"}`;
    premChip.textContent = t(loc, progress.premiumUnlocked ? "season.premiumActive" : "season.premiumLocked");

    hTier.textContent = t(loc, "season.colTier");
    hFree.textContent = t(loc, "season.colFree");
    hPrem.textContent = t(loc, "season.colPremium");

    listWrap.innerHTML = "";
    const tierCount = Math.min(64, Math.max(10, progress.tier + 2));
    for (let tier = 1; tier <= tierCount; tier += 1) {
      const row = doc.createElement("div");
      row.className = `wydm-season-row ${tier <= progress.tier ? "is-reached" : "is-unreached"}`;

      const tierCell = doc.createElement("div");
      tierCell.className = "wydm-season-tier-num";
      tierCell.textContent = `#${tier}`;

      const freeEval = evaluateTierClaimState(progress, tier, false);
      const freeCell = doc.createElement("div");
      freeCell.className = "wydm-season-track-cell";
      const freeReward = doc.createElement("span");
      freeReward.className = "wydm-reward-text";
      freeReward.textContent = t(loc, "season.rewardGold", { gold: (tier * 50000).toLocaleString("en-US") });
      const freeBtn = doc.createElement("button");
      freeBtn.type = "button";
      freeBtn.className = `wydm-btn wydm-btn-sm wydm-claim-btn is-${freeEval.status}`;
      freeBtn.textContent = labelForStatus(loc, freeEval.status);
      freeBtn.disabled = freeEval.disabled;
      if (freeEval.disabled) freeBtn.setAttribute("disabled", "true");
      freeBtn.setAttribute("data-testid", `season-claim-free-${tier}`);
      freeBtn.addEventListener("click", () => claimTier(tier, false));
      freeCell.appendChild(freeReward);
      freeCell.appendChild(freeBtn);

      const premEval = evaluateTierClaimState(progress, tier, true);
      const premCell = doc.createElement("div");
      premCell.className = "wydm-season-track-cell is-premium";
      const premReward = doc.createElement("span");
      premReward.className = "wydm-reward-text";
      premReward.textContent = t(loc, "season.rewardGold", { gold: (tier * 100000).toLocaleString("en-US") });
      const premBtn = doc.createElement("button");
      premBtn.type = "button";
      premBtn.className = `wydm-btn wydm-btn-sm wydm-claim-btn is-${premEval.status}`;
      premBtn.textContent = labelForStatus(loc, premEval.status);
      premBtn.disabled = premEval.disabled;
      if (premEval.disabled) premBtn.setAttribute("disabled", "true");
      premBtn.setAttribute("data-testid", `season-claim-premium-${tier}`);
      premBtn.addEventListener("click", () => claimTier(tier, true));
      premCell.appendChild(premReward);
      premCell.appendChild(premBtn);

      row.appendChild(tierCell);
      row.appendChild(freeCell);
      row.appendChild(premCell);
      listWrap.appendChild(row);
    }

    statusLine.textContent = statusText;
    statusLine.className = `wydm-status is-${statusTone}`;
  }

  function refresh() {
    const parsed = readWasmJson(getModule(), "_wyd_get_season_progress_json");
    if (parsed) {
      progress = parseSeasonProgress(parsed);
    }
    render();
    return progress;
  }

  function requestProgress() {
    const M = getModule();
    let sent = false;
    if (M && typeof M._wyd_send_season_progress_req === "function") {
      sent = M._wyd_send_season_progress_req() !== 0;
    }
    refresh();
    const loc = getLocale();
    if (sent) {
      statusTone = "ok";
      statusText = t(loc, "app.commandSent");
    } else {
      statusTone = "warn";
      statusText = t(loc, "app.offlineNotice");
    }
    onStatus(statusText, statusTone);
    render();
    return sent;
  }

  function claimTier(tier, premiumTrack = false) {
    const check = evaluateTierClaimState(progress, tier, premiumTrack);
    if (!check.canClaim) return false;
    const M = getModule();
    if (!M || typeof M._wyd_send_season_claim !== "function") {
      statusTone = "warn";
      statusText = t(getLocale(), "app.commandFailed");
      render();
      return false;
    }
    const sent = M._wyd_send_season_claim(progress.seasonId >>> 0, tier | 0, premiumTrack ? 1 : 0) !== 0;
    const loc = getLocale();
    if (sent) {
      statusTone = "ok";
      statusText = t(loc, "season.claimSent", {
        tier,
        track: t(loc, premiumTrack ? "season.trackPremium" : "season.trackFree"),
      });
    } else {
      statusTone = "warn";
      statusText = t(loc, "app.commandFailed");
    }
    onStatus(statusText, statusTone);
    render();
    return sent;
  }

  refreshBtn.addEventListener("click", () => requestProgress());

  refresh();

  return {
    id: "season",
    element: root,
    getState: () => ({ ...progress }),
    refresh,
    requestProgress,
    claimTier,
    renderLocale: render,
  };
}
