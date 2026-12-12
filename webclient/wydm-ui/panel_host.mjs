import { SUPPORTED_LOCALES, normalizeLocale, t } from "./i18n.mjs";
import { createEnhancePanel } from "./enhance_panel.mjs";
import { createTransferPanel } from "./transfer_panel.mjs";
import { createPresetEditor } from "./preset_editor.mjs";
import { createSeasonPassPanel } from "./season_pass_panel.mjs";
import { createArenaAutoHuntPanel } from "./arena_autohunt_panel.mjs";
import { createAuthPanel } from "./auth_panel.mjs";

const LOCALE_STORAGE_KEY = "openwyd.wydmLocale.v1";

export const ISOLATED_EVENTS = Object.freeze([
  "mousedown",
  "mouseup",
  "mousemove",
  "pointerdown",
  "pointerup",
  "pointermove",
  "click",
  "dblclick",
  "wheel",
  "touchstart",
  "touchmove",
  "touchend",
  "keydown",
  "keyup",
  "keypress",
  "compositionstart",
  "compositionupdate",
  "compositionend",
]);

const LOCALE_LABELS = Object.freeze({
  en: "EN",
  zh: "中文",
  pt: "PT",
});

function isolateEvents(el, onEscape) {
  for (const type of ISOLATED_EVENTS) {
    el.addEventListener(type, (e) => {
      e.stopPropagation();
      if (type === "keydown" && e.key === "Escape" && typeof onEscape === "function") {
        e.preventDefault();
        onEscape();
      }
    });
  }
}

function resolveInitialLocale(explicitLocale) {
  if (explicitLocale) return normalizeLocale(explicitLocale);
  try {
    const query = new URLSearchParams(globalThis.window?.location?.search || "");
    const qLang = query.get("lang") || query.get("locale");
    if (qLang) return normalizeLocale(qLang);
    const saved = globalThis.window?.localStorage?.getItem(LOCALE_STORAGE_KEY);
    if (saved) return normalizeLocale(saved);
    const navLang = globalThis.navigator?.language;
    if (navLang) return normalizeLocale(navLang);
  } catch {
    // Fallback to English if storage/location is unavailable.
  }
  return "en";
}

export function mountWydMPanels({
  rootDocument = globalThis.document,
  getModule = () => globalThis.Module,
  locale,
} = {}) {
  if (!rootDocument || rootDocument.getElementById("openwyd-wydm-panels")) {
    return null;
  }

  const linkId = "openwyd-wydm-panels-css";
  if (!rootDocument.getElementById(linkId) && rootDocument.head) {
    const link = rootDocument.createElement("link");
    link.id = linkId;
    link.rel = "stylesheet";
    link.href = new URL("./wydm_panels.css", import.meta.url).href;
    rootDocument.head.appendChild(link);
  }

  let currentLocale = resolveInitialLocale(locale);
  let activePanelId = null;
  let dockCollapsed = false;

  const getLocale = () => currentLocale;

  const panelList = [
    createAuthPanel({ doc: rootDocument, getLocale }),
    createEnhancePanel({ doc: rootDocument, getModule, getLocale }),
    createTransferPanel({ doc: rootDocument, getModule, getLocale }),
    createPresetEditor({ doc: rootDocument, getModule, getLocale }),
    createSeasonPassPanel({ doc: rootDocument, getModule, getLocale }),
    createArenaAutoHuntPanel({ doc: rootDocument, getModule, getLocale }),
  ];
  const panelsById = new Map(panelList.map((p) => [p.id, p]));

  const root = rootDocument.createElement("div");
  root.id = "openwyd-wydm-panels";
  root.setAttribute("data-openwyd-wydm-panels", "1");

  // Compact top-left dock (unobtrusive on both 1280x720 desktop and 915x412 mobile landscape)
  const dock = rootDocument.createElement("nav");
  dock.className = "wydm-dock";
  dock.setAttribute("aria-label", "WYD M Systems");
  dock.setAttribute("data-testid", "wydm-dock");
  isolateEvents(dock);

  const brandBtn = rootDocument.createElement("button");
  brandBtn.type = "button";
  brandBtn.className = "wydm-dock-brand";
  brandBtn.setAttribute("data-testid", "wydm-dock-toggle");
  brandBtn.addEventListener("click", () => {
    dockCollapsed = !dockCollapsed;
    dock.classList.toggle("is-collapsed", dockCollapsed);
    brandBtn.setAttribute("aria-expanded", dockCollapsed ? "false" : "true");
    if (activePanelId === null) releaseOverlayFocus();
  });
  dock.appendChild(brandBtn);

  const dockItems = rootDocument.createElement("div");
  dockItems.className = "wydm-dock-items";
  const dockButtons = new Map();
  for (const panel of panelList) {
    const btn = rootDocument.createElement("button");
    btn.type = "button";
    btn.className = "wydm-dock-btn";
    btn.setAttribute("data-testid", `wydm-dock-${panel.id}`);
    btn.addEventListener("click", () => togglePanel(panel.id));
    dockButtons.set(panel.id, btn);
    dockItems.appendChild(btn);
  }

  const dockLocaleGroup = rootDocument.createElement("div");
  dockLocaleGroup.className = "wydm-locale-group";
  const dockLocaleBtns = new Map();
  for (const loc of SUPPORTED_LOCALES) {
    const btn = rootDocument.createElement("button");
    btn.type = "button";
    btn.className = "wydm-locale-btn";
    btn.textContent = LOCALE_LABELS[loc];
    btn.setAttribute("data-testid", `wydm-locale-${loc}`);
    btn.addEventListener("click", () => {
      setLocale(loc);
      if (activePanelId === null) releaseOverlayFocus();
    });
    dockLocaleBtns.set(loc, btn);
    dockLocaleGroup.appendChild(btn);
  }
  dockItems.appendChild(dockLocaleGroup);
  dock.appendChild(dockItems);

  // Modal Overlay & Card
  const overlay = rootDocument.createElement("div");
  overlay.className = "wydm-overlay";
  overlay.setAttribute("data-testid", "wydm-modal-overlay");
  overlay.style.display = "none";
  isolateEvents(overlay, () => closePanel());
  overlay.addEventListener("click", (e) => {
    if (e.target === overlay) closePanel();
  });

  const modal = rootDocument.createElement("div");
  modal.className = "wydm-modal";
  modal.tabIndex = -1;
  modal.setAttribute("tabindex", "-1");
  modal.setAttribute("role", "dialog");
  modal.setAttribute("aria-modal", "true");
  modal.setAttribute("data-testid", "wydm-modal");
  isolateEvents(modal, () => closePanel());

  const modalHeader = rootDocument.createElement("header");
  modalHeader.className = "wydm-modal-header";

  const modalTabs = rootDocument.createElement("div");
  modalTabs.className = "wydm-modal-tabs";
  const modalTabBtns = new Map();
  for (const panel of panelList) {
    const btn = rootDocument.createElement("button");
    btn.type = "button";
    btn.className = "wydm-tab-btn";
    btn.setAttribute("data-testid", `wydm-tab-${panel.id}`);
    btn.addEventListener("click", () => openPanel(panel.id));
    modalTabBtns.set(panel.id, btn);
    modalTabs.appendChild(btn);
  }

  const modalTools = rootDocument.createElement("div");
  modalTools.className = "wydm-modal-tools";

  const modalLocaleGroup = rootDocument.createElement("div");
  modalLocaleGroup.className = "wydm-locale-group";
  const modalLocaleBtns = new Map();
  for (const loc of SUPPORTED_LOCALES) {
    const btn = rootDocument.createElement("button");
    btn.type = "button";
    btn.className = "wydm-locale-btn";
    btn.textContent = LOCALE_LABELS[loc];
    btn.setAttribute("data-testid", `wydm-modal-locale-${loc}`);
    btn.addEventListener("click", () => setLocale(loc));
    modalLocaleBtns.set(loc, btn);
    modalLocaleGroup.appendChild(btn);
  }

  const closeBtn = rootDocument.createElement("button");
  closeBtn.type = "button";
  closeBtn.className = "wydm-close-btn";
  closeBtn.setAttribute("data-testid", "wydm-modal-close");
  closeBtn.addEventListener("click", () => closePanel());

  modalTools.appendChild(modalLocaleGroup);
  modalTools.appendChild(closeBtn);
  modalHeader.appendChild(modalTabs);
  modalHeader.appendChild(modalTools);

  const modalBody = rootDocument.createElement("div");
  modalBody.className = "wydm-modal-body";
  modalBody.setAttribute("data-testid", "wydm-modal-body");

  for (const panel of panelList) {
    panel.element.style.display = "none";
    modalBody.appendChild(panel.element);
  }

  modal.appendChild(modalHeader);
  modal.appendChild(modalBody);
  overlay.appendChild(modal);

  root.appendChild(dock);
  root.appendChild(overlay);
  rootDocument.body.appendChild(root);

  function syncChrome() {
    const loc = currentLocale;
    brandBtn.textContent = t(loc, "app.brand");
    closeBtn.textContent = "×";
    closeBtn.setAttribute("aria-label", t(loc, "app.close"));

    for (const panel of panelList) {
      const label = t(loc, `tab.${panel.id}`);
      const isActive = panel.id === activePanelId;
      const dBtn = dockButtons.get(panel.id);
      if (dBtn) {
        dBtn.textContent = label;
        dBtn.classList.toggle("is-active", isActive);
        dBtn.setAttribute("aria-pressed", isActive ? "true" : "false");
      }
      const tBtn = modalTabBtns.get(panel.id);
      if (tBtn) {
        tBtn.textContent = label;
        tBtn.classList.toggle("is-active", isActive);
        tBtn.setAttribute("aria-selected", isActive ? "true" : "false");
      }
      panel.element.style.display = isActive ? "block" : "none";
    }

    for (const locCode of SUPPORTED_LOCALES) {
      const active = locCode === currentLocale;
      dockLocaleBtns.get(locCode)?.classList.toggle("is-active", active);
      modalLocaleBtns.get(locCode)?.classList.toggle("is-active", active);
    }

    overlay.style.display = activePanelId ? "flex" : "none";
    overlay.classList.toggle("is-open", Boolean(activePanelId));
    rootDocument.body?.classList?.toggle("wydm-panel-open", Boolean(activePanelId));
  }

  let escapeListenerAttached = false;

  function releaseOverlayFocus() {
    const active = rootDocument.activeElement;
    if (active && root.contains(active) && typeof active.blur === "function") {
      active.blur();
    }
  }

  const onEscapeKeyDown = (e) => {
    if (activePanelId !== null && e.key === "Escape") {
      e.preventDefault();
      e.stopPropagation();
      closePanel();
    }
  };

  function attachEscapeListener() {
    if (escapeListenerAttached) return;
    escapeListenerAttached = true;
    rootDocument.addEventListener?.("keydown", onEscapeKeyDown, true);
    if (globalThis.window && globalThis.window !== rootDocument) {
      globalThis.window.addEventListener?.("keydown", onEscapeKeyDown, true);
    }
  }

  function detachEscapeListener() {
    if (!escapeListenerAttached) return;
    escapeListenerAttached = false;
    rootDocument.removeEventListener?.("keydown", onEscapeKeyDown, true);
    if (globalThis.window && globalThis.window !== rootDocument) {
      globalThis.window.removeEventListener?.("keydown", onEscapeKeyDown, true);
    }
  }

  function openPanel(panelId) {
    if (!panelsById.has(panelId)) return false;
    activePanelId = panelId;
    const panel = panelsById.get(panelId);
    panel.refresh?.();
    syncChrome();
    attachEscapeListener();
    if (typeof modal.focus === "function") {
      modal.focus({ preventScroll: true });
    }
    return true;
  }

  function closePanel() {
    if (activePanelId === null) return false;
    activePanelId = null;
    detachEscapeListener();
    syncChrome();
    releaseOverlayFocus();
    return true;
  }

  function togglePanel(panelId) {
    if (activePanelId === panelId) {
      return closePanel();
    }
    return openPanel(panelId);
  }

  function setLocale(nextLocale) {
    currentLocale = normalizeLocale(nextLocale);
    try {
      globalThis.window?.localStorage?.setItem(LOCALE_STORAGE_KEY, currentLocale);
    } catch {
      // Optional storage
    }
    for (const panel of panelList) {
      panel.renderLocale?.();
    }
    syncChrome();
    return currentLocale;
  }

  function refreshActive() {
    if (!activePanelId) return;
    panelsById.get(activePanelId)?.refresh?.();
  }

  function unmount() {
    detachEscapeListener();
    releaseOverlayFocus();
    rootDocument.body?.classList?.remove("wydm-panel-open");
    root.remove();
    if (globalThis.window && globalThis.window.openwydPanels === api) {
      delete globalThis.window.openwydPanels;
    }
  }

  syncChrome();

  const api = {
    root,
    dock,
    overlay,
    modal,
    openPanel,
    closePanel,
    togglePanel,
    getActivePanel: () => activePanelId,
    setLocale,
    getLocale,
    panels: Object.fromEntries(panelsById.entries()),
    refreshActive,
    unmount,
  };

  if (globalThis.window) {
    globalThis.window.openwydPanels = api;
  }
  return api;
}
