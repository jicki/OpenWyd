const TAB_DEFS = [
  { id: "mail", label: "邮件箱" },
  { id: "events", label: "活动日历" },
  { id: "rankings", label: "排行榜" },
];

const RANKING_CATEGORIES = [
  { id: "level", label: "等级榜" },
  { id: "arena", label: "竞技场" },
  { id: "guild", label: "公会榜" },
];

const EVENT_TYPE_LABELS = {
  double_exp: "经验加成",
  double_drop: "掉率加成",
  boss_rush: "首领讨伐",
  festival: "节日庆典",
  season_boost: "赛季冲刺",
};

function formatMailStatus(code) {
  switch (Number(code || 0)) {
    case 1:
      return "该邮件附件已领取";
    case 2:
      return "邮件不存在或已过期";
    case 3:
      return "邮件操作失败，请稍后重试";
    case 4:
      return "背包空间不足，请清理背包后重试";
    default:
      return "";
  }
}

function formatAttachmentSummary(mail) {
  const parts = [];
  if (Number(mail.rewardExp || 0) > 0) parts.push(`经验 +${mail.rewardExp}`);
  if (Number(mail.rewardGold || 0) > 0) parts.push(`金币 +${mail.rewardGold}`);
  if (Number(mail.rewardItemId || 0) > 0) {
    const qty = Math.max(1, Number(mail.rewardItemQty || 1));
    parts.push(`道具 #${mail.rewardItemId} x${qty}`);
  }
  return parts.join(" · ");
}

export function createLiveOpsDrawer({ rootDocument, bridge, fetchImpl = globalThis.fetch } = {}) {
  const doc = rootDocument;
  const root = doc.createElement("div");
  root.className = "wydm-drawer-section wydm-liveops-drawer";
  root.setAttribute("data-drawer-content", "liveops");

  let activeTab = "mail";
  let activeRankCategory = "level";
  let lastMailSig = "";
  let feedData = { config_version: 0, active_season: null, announcements: [], events: [] };
  let rankingsData = { category: "level", rankings: [] };
  let disposed = false;

  const tabRow = doc.createElement("div");
  tabRow.className = "wydm-tab-row";
  const tabButtons = new Map();
  for (const def of TAB_DEFS) {
    const btn = doc.createElement("button");
    btn.type = "button";
    btn.className = "wydm-tab-btn";
    btn.setAttribute("data-liveops-tab", def.id);
    btn.textContent = def.label;
    btn.addEventListener("click", () => {
      selectTab(def.id);
    });
    tabRow.appendChild(btn);
    tabButtons.set(def.id, btn);
  }
  root.appendChild(tabRow);

  // --- Mail Pane ---
  const mailPane = doc.createElement("div");
  mailPane.className = "wydm-liveops-pane";
  mailPane.setAttribute("data-liveops-pane", "mail");

  const mailHeader = doc.createElement("div");
  mailHeader.className = "wydm-list-row";
  const mailSummaryEl = doc.createElement("span");
  mailSummaryEl.textContent = "未读邮件 0 封";
  const mailRefreshBtn = doc.createElement("button");
  mailRefreshBtn.type = "button";
  mailRefreshBtn.className = "wydm-secondary-btn";
  mailRefreshBtn.setAttribute("data-action", "refresh-mail");
  mailRefreshBtn.textContent = "刷新邮件";
  mailRefreshBtn.addEventListener("click", () => {
    bridge?.sendMailAction?.(0, 0);
  });
  mailHeader.appendChild(mailSummaryEl);
  mailHeader.appendChild(mailRefreshBtn);
  mailPane.appendChild(mailHeader);

  const mailStatusEl = doc.createElement("div");
  mailStatusEl.className = "wydm-status-msg wydm-liveops-status";
  mailStatusEl.hidden = true;
  mailPane.appendChild(mailStatusEl);

  const mailListEl = doc.createElement("div");
  mailListEl.className = "wydm-drawer-list wydm-mail-list";
  mailPane.appendChild(mailListEl);
  root.appendChild(mailPane);

  // --- Events & Announcements Pane ---
  const eventsPane = doc.createElement("div");
  eventsPane.className = "wydm-liveops-pane";
  eventsPane.setAttribute("data-liveops-pane", "events");
  eventsPane.hidden = true;

  const eventsHeader = doc.createElement("div");
  eventsHeader.className = "wydm-list-row";
  const seasonMetaEl = doc.createElement("span");
  seasonMetaEl.textContent = "运营活动与全服公告";
  const eventsRefreshBtn = doc.createElement("button");
  eventsRefreshBtn.type = "button";
  eventsRefreshBtn.className = "wydm-secondary-btn";
  eventsRefreshBtn.setAttribute("data-action", "refresh-events");
  eventsRefreshBtn.textContent = "刷新活动";
  eventsRefreshBtn.addEventListener("click", () => {
    refreshFeed();
  });
  eventsHeader.appendChild(seasonMetaEl);
  eventsHeader.appendChild(eventsRefreshBtn);
  eventsPane.appendChild(eventsHeader);

  const eventsSubtitle = doc.createElement("div");
  eventsSubtitle.className = "wydm-drawer-subtitle";
  eventsSubtitle.textContent = "进行中的活动";
  eventsPane.appendChild(eventsSubtitle);

  const eventsListEl = doc.createElement("div");
  eventsListEl.className = "wydm-drawer-list wydm-events-list";
  eventsPane.appendChild(eventsListEl);

  const annSubtitle = doc.createElement("div");
  annSubtitle.className = "wydm-drawer-subtitle";
  annSubtitle.textContent = "全服公告";
  eventsPane.appendChild(annSubtitle);

  const annListEl = doc.createElement("div");
  annListEl.className = "wydm-drawer-list wydm-announcements-list";
  eventsPane.appendChild(annListEl);
  root.appendChild(eventsPane);

  // --- Rankings Pane ---
  const rankingsPane = doc.createElement("div");
  rankingsPane.className = "wydm-liveops-pane";
  rankingsPane.setAttribute("data-liveops-pane", "rankings");
  rankingsPane.hidden = true;

  const rankCatRow = doc.createElement("div");
  rankCatRow.className = "wydm-tab-row";
  const rankCatButtons = new Map();
  for (const cat of RANKING_CATEGORIES) {
    const btn = doc.createElement("button");
    btn.type = "button";
    btn.className = "wydm-tab-btn";
    btn.setAttribute("data-ranking-category", cat.id);
    btn.textContent = cat.label;
    btn.addEventListener("click", () => {
      refreshRankings(cat.id);
    });
    rankCatRow.appendChild(btn);
    rankCatButtons.set(cat.id, btn);
  }
  rankingsPane.appendChild(rankCatRow);

  const rankListEl = doc.createElement("div");
  rankListEl.className = "wydm-drawer-list wydm-rankings-list";
  rankingsPane.appendChild(rankListEl);
  root.appendChild(rankingsPane);

  function updateTabUi() {
    for (const [id, btn] of tabButtons.entries()) {
      btn.classList.toggle("is-active", id === activeTab);
    }
    mailPane.hidden = activeTab !== "mail";
    eventsPane.hidden = activeTab !== "events";
    rankingsPane.hidden = activeTab !== "rankings";
  }

  function updateRankCategoryUi() {
    for (const [id, btn] of rankCatButtons.entries()) {
      btn.classList.toggle("is-active", id === activeRankCategory);
    }
  }

  function renderMailPane(mailState) {
    const unread = Number(mailState?.unreadCount || 0);
    const lastStatus = Number(mailState?.lastStatus || 0);
    const mails = Array.isArray(mailState?.mails) ? mailState.mails : [];

    mailSummaryEl.textContent = `未读邮件 ${unread} 封 · 共 ${mails.length} 封`;
    const statusText = formatMailStatus(lastStatus);
    mailStatusEl.textContent = statusText;
    mailStatusEl.hidden = !statusText;
    mailStatusEl.classList.toggle("is-warning", lastStatus === 4 || lastStatus === 3);

    const sig = JSON.stringify({ unread, lastStatus, mails });
    if (sig === lastMailSig) return;
    lastMailSig = sig;

    mailListEl.innerHTML = "";
    if (mails.length === 0) {
      const emptyRow = doc.createElement("div");
      emptyRow.className = "wydm-list-row";
      emptyRow.textContent = "暂无系统邮件，点击“刷新邮件”同步最新收件箱";
      mailListEl.appendChild(emptyRow);
      return;
    }

    for (const mail of mails) {
      const card = doc.createElement("div");
      card.className = "wydm-liveops-card";
      card.setAttribute("data-mail-id", String(mail.mailId));

      const titleRow = doc.createElement("div");
      titleRow.className = "wydm-liveops-card-head";
      const titleEl = doc.createElement("span");
      titleEl.className = "wydm-liveops-card-title";
      titleEl.textContent = mail.title || `系统邮件 #${mail.mailId}`;
      const badgeEl = doc.createElement("span");
      badgeEl.className = "wydm-liveops-pill";
      badgeEl.textContent = mail.hasAttachment
        ? mail.claimed
          ? "已领取"
          : "含附件"
        : mail.read
          ? "已读"
          : "未读";
      titleRow.appendChild(titleEl);
      titleRow.appendChild(badgeEl);
      card.appendChild(titleRow);

      if (mail.body) {
        const bodyEl = doc.createElement("div");
        bodyEl.className = "wydm-liveops-card-body";
        bodyEl.textContent = mail.body;
        card.appendChild(bodyEl);
      }

      const attachSummary = formatAttachmentSummary(mail);
      if (attachSummary) {
        const rewardEl = doc.createElement("div");
        rewardEl.className = "wydm-liveops-reward";
        rewardEl.textContent = `附件：${attachSummary}`;
        card.appendChild(rewardEl);
      }

      const actionsRow = doc.createElement("div");
      actionsRow.className = "wydm-row-actions";

      if (!mail.read) {
        const readBtn = doc.createElement("button");
        readBtn.type = "button";
        readBtn.className = "wydm-secondary-btn";
        readBtn.setAttribute("data-mail-read", String(mail.mailId));
        readBtn.textContent = "标为已读";
        readBtn.addEventListener("click", () => {
          bridge?.sendMailAction?.(1, mail.mailId);
        });
        actionsRow.appendChild(readBtn);
      }

      if (mail.hasAttachment && !mail.claimed) {
        const claimBtn = doc.createElement("button");
        claimBtn.type = "button";
        claimBtn.className = "wydm-secondary-btn wydm-claim-btn";
        claimBtn.setAttribute("data-mail-claim", String(mail.mailId));
        claimBtn.textContent = "领取附件";
        claimBtn.addEventListener("click", () => {
          bridge?.sendMailAction?.(2, mail.mailId);
        });
        actionsRow.appendChild(claimBtn);
      }

      const delBtn = doc.createElement("button");
      delBtn.type = "button";
      delBtn.className = "wydm-secondary-btn";
      delBtn.setAttribute("data-mail-delete", String(mail.mailId));
      delBtn.textContent = "删除";
      delBtn.addEventListener("click", () => {
        bridge?.sendMailAction?.(3, mail.mailId);
      });
      actionsRow.appendChild(delBtn);

      card.appendChild(actionsRow);
      mailListEl.appendChild(card);
    }
  }

  function renderFeedPane() {
    const season = feedData?.active_season;
    if (season && (season.name || season.season_id)) {
      seasonMetaEl.textContent = `当前赛季：${season.name || `S${season.season_id}`} · 配置 v${feedData.config_version || 1}`;
    } else {
      seasonMetaEl.textContent = `运营活动与公告 · 配置 v${feedData?.config_version || 1}`;
    }

    const events = Array.isArray(feedData?.events) ? feedData.events : [];
    eventsListEl.innerHTML = "";
    if (events.length === 0) {
      const empty = doc.createElement("div");
      empty.className = "wydm-list-row";
      empty.textContent = "当前暂无进行中的运营活动";
      eventsListEl.appendChild(empty);
    } else {
      for (const ev of events) {
        const card = doc.createElement("div");
        card.className = "wydm-liveops-card";
        const head = doc.createElement("div");
        head.className = "wydm-liveops-card-head";
        const title = doc.createElement("span");
        title.className = "wydm-liveops-card-title";
        title.textContent = ev.title || ev.event_key || "运营活动";
        const tag = doc.createElement("span");
        tag.className = "wydm-liveops-pill";
        tag.textContent = EVENT_TYPE_LABELS[ev.event_type] || ev.event_type || "活动";
        head.appendChild(title);
        head.appendChild(tag);
        card.appendChild(head);

        if (ev.description) {
          const desc = doc.createElement("div");
          desc.className = "wydm-liveops-card-body";
          desc.textContent = ev.description;
          card.appendChild(desc);
        }
        eventsListEl.appendChild(card);
      }
    }

    const announcements = Array.isArray(feedData?.announcements) ? feedData.announcements : [];
    annListEl.innerHTML = "";
    if (announcements.length === 0) {
      const empty = doc.createElement("div");
      empty.className = "wydm-list-row";
      empty.textContent = "暂无全服公告";
      annListEl.appendChild(empty);
    } else {
      for (const ann of announcements) {
        const row = doc.createElement("div");
        row.className = "wydm-liveops-card";
        const head = doc.createElement("div");
        head.className = "wydm-liveops-card-title";
        head.textContent = ann.title || "系统公告";
        row.appendChild(head);
        if (ann.body) {
          const body = doc.createElement("div");
          body.className = "wydm-liveops-card-body";
          body.textContent = ann.body;
          row.appendChild(body);
        }
        annListEl.appendChild(row);
      }
    }
  }

  function renderRankingsPane() {
    updateRankCategoryUi();
    const rows = Array.isArray(rankingsData?.rankings) ? rankingsData.rankings : [];
    rankListEl.innerHTML = "";
    if (rows.length === 0) {
      const empty = doc.createElement("div");
      empty.className = "wydm-list-row";
      empty.textContent = "暂无排行榜数据";
      rankListEl.appendChild(empty);
      return;
    }

    for (const r of rows) {
      const row = doc.createElement("div");
      row.className = "wydm-list-row";
      const left = doc.createElement("span");
      left.textContent = `#${r.rank || 0} ${r.name || "未知"}`;
      const right = doc.createElement("span");
      right.className = "wydm-liveops-rank-score";
      if (activeRankCategory === "guild") {
        right.textContent = `Lv.${r.level || 0} · 成员 ${r.member_count || 0} · 积分 ${r.score || 0}`;
      } else if (activeRankCategory === "arena") {
        right.textContent = `Lv.${r.level || 0} · 胜场/积分 ${r.score || 0}`;
      } else {
        right.textContent = `Lv.${r.level || 0} · 经验 ${r.score || 0}`;
      }
      row.appendChild(left);
      row.appendChild(right);
      rankListEl.appendChild(row);
    }
  }

  async function refreshFeed() {
    if (disposed || typeof fetchImpl !== "function") return null;
    try {
      const res = await fetchImpl("/api/liveops/feed");
      if (!res || !res.ok) return null;
      const data = await res.json();
      if (disposed || !data || typeof data !== "object") return null;
      feedData = data;
      renderFeedPane();
      return data;
    } catch {
      return null;
    }
  }

  async function refreshRankings(category = activeRankCategory) {
    activeRankCategory = category || "level";
    updateRankCategoryUi();
    if (disposed || typeof fetchImpl !== "function") return null;
    try {
      const url = `/api/liveops/rankings?category=${encodeURIComponent(activeRankCategory)}&limit=50`;
      const res = await fetchImpl(url);
      if (!res || !res.ok) return null;
      const data = await res.json();
      if (disposed || !data || typeof data !== "object") return null;
      rankingsData = data;
      renderRankingsPane();
      return data;
    } catch {
      return null;
    }
  }

  function selectTab(tabId) {
    if (!tabButtons.has(tabId)) return;
    activeTab = tabId;
    updateTabUi();
    if (tabId === "mail") {
      bridge?.sendMailAction?.(0, 0);
    } else if (tabId === "events") {
      refreshFeed();
    } else if (tabId === "rankings") {
      refreshRankings(activeRankCategory);
    }
  }

  updateTabUi();
  updateRankCategoryUi();
  renderFeedPane();
  renderRankingsPane();

  return {
    id: "liveops",
    title: "邮件 · 活动 · 排行",
    root,
    selectTab,
    refreshFeed,
    refreshRankings,
    render(snapshot) {
      if (disposed || !snapshot) return;
      renderMailPane(snapshot.mail || { unreadCount: 0, lastStatus: 0, mails: [] });
    },
    dispose() {
      disposed = true;
      root.remove();
    },
  };
}
