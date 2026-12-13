const UI_MODE_STORAGE_KEY = "openwyd.uiMode";
const LOCALE_STORAGE_KEY = "openwyd.locale";

export function createSettingsDrawer({
  rootDocument,
  targetWindow = globalThis.window,
  bridge,
  onTogglePowerSave = null,
  onSwitchUiMode = null,
} = {}) {
  const doc = rootDocument;
  const root = doc.createElement("div");
  root.className = "wydm-drawer-section";
  root.setAttribute("data-drawer-content", "settings");

  // UI Mode toggle (WYD M Mobile vs Classic 7.69)
  const uiRow = doc.createElement("div");
  uiRow.className = "wydm-list-row";
  const uiLabel = doc.createElement("span");
  uiLabel.textContent = "界面模式";
  const uiBtns = doc.createElement("div");
  uiBtns.className = "wydm-row-actions";

  const mobileBtn = doc.createElement("button");
  mobileBtn.type = "button";
  mobileBtn.className = "wydm-secondary-btn";
  mobileBtn.textContent = "WYD M 移动版";
  mobileBtn.setAttribute("data-action", "switch-ui-mobile");
  mobileBtn.addEventListener("click", () => {
    try {
      targetWindow?.localStorage?.setItem(UI_MODE_STORAGE_KEY, "mobile");
    } catch {
      // ignore
    }
    bridge?.setUiChromeMode?.(1);
    onSwitchUiMode?.("mobile");
  });

  const classicBtn = doc.createElement("button");
  classicBtn.type = "button";
  classicBtn.className = "wydm-secondary-btn";
  classicBtn.textContent = "经典 7.69 UI";
  classicBtn.setAttribute("data-action", "switch-ui-classic");
  classicBtn.addEventListener("click", () => {
    try {
      targetWindow?.localStorage?.setItem(UI_MODE_STORAGE_KEY, "classic");
    } catch {
      // ignore
    }
    bridge?.setUiChromeMode?.(0);
    onSwitchUiMode?.("classic");
  });

  uiBtns.appendChild(mobileBtn);
  uiBtns.appendChild(classicBtn);
  uiRow.appendChild(uiLabel);
  uiRow.appendChild(uiBtns);
  root.appendChild(uiRow);

  // Locale switcher (zh-CN / en / pt)
  const localeRow = doc.createElement("div");
  localeRow.className = "wydm-list-row";
  const localeLabel = doc.createElement("span");
  localeLabel.textContent = "语言 (Locale)";
  const localeSelect = doc.createElement("select");
  localeSelect.className = "wydm-select";
  localeSelect.setAttribute("data-field", "settings-locale");
  for (const [val, text] of [
    ["zh-CN", "简体中文"],
    ["en", "English"],
    ["pt", "Português"],
  ]) {
    const opt = doc.createElement("option");
    opt.value = val;
    opt.textContent = text;
    localeSelect.appendChild(opt);
  }
  localeSelect.addEventListener("change", () => {
    try {
      targetWindow?.localStorage?.setItem(LOCALE_STORAGE_KEY, localeSelect.value);
    } catch {
      // ignore
    }
  });
  localeRow.appendChild(localeLabel);
  localeRow.appendChild(localeSelect);
  root.appendChild(localeRow);

  // Power-save button
  const powerRow = doc.createElement("div");
  powerRow.className = "wydm-list-row";
  const powerLabel = doc.createElement("span");
  powerLabel.textContent = "挂机省电模式 (15 FPS)";
  const powerBtn = doc.createElement("button");
  powerBtn.type = "button";
  powerBtn.className = "wydm-secondary-btn";
  powerBtn.textContent = "进入省电";
  powerBtn.setAttribute("data-action", "settings-powersave");
  powerBtn.addEventListener("click", () => onTogglePowerSave?.());
  powerRow.appendChild(powerLabel);
  powerRow.appendChild(powerBtn);
  root.appendChild(powerRow);

  // Auto-potion thresholds
  const potRow = doc.createElement("div");
  potRow.className = "wydm-list-row";
  const potLabel = doc.createElement("span");
  potLabel.textContent = "自动喝药阈值 (HP 50% / MP 30%)";
  const potBtn = doc.createElement("button");
  potBtn.type = "button";
  potBtn.className = "wydm-secondary-btn";
  potBtn.textContent = "应用挂机喝药";
  potBtn.addEventListener("click", () => {
    bridge?.setAutoHuntConfig?.({ enabled: true, hpPct: 50, mpPct: 30, radius: 10, autoUseSkill: true });
  });
  potRow.appendChild(potLabel);
  potRow.appendChild(potBtn);
  root.appendChild(potRow);

  function render(snapshot) {
    if (!snapshot) return;
    const isMobileChrome = Number(snapshot.state?.chromeMode ?? 1) === 1;
    mobileBtn.classList.toggle("is-selected", isMobileChrome);
    classicBtn.classList.toggle("is-selected", !isMobileChrome);
  }

  return {
    id: "settings",
    title: "系统设置",
    root,
    render,
    dispose() {
      root.remove();
    },
  };
}
