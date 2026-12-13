import { createWasmGameBridge } from "./bridge/wasm_bridge_adapter.mjs";
import { createKeyboardMouseMapper } from "./input/keyboard_mouse_mapper.mjs";
import { createLoginScene } from "./scenes/login_scene.mjs";
import { createSelectCharScene } from "./scenes/select_char_scene.mjs";
import { createFieldHud } from "./scenes/field_hud.mjs";
import { createPowerSaveOverlay } from "./scenes/power_save_overlay.mjs";
import { createDrawerHost } from "./drawers/drawer_host.mjs";

export const UI_MODE_STORAGE_KEY = "openwyd.uiMode";

export function resolveUiMode(win = globalThis.window) {
  try {
    const search = win?.location?.search || "";
    const params = new URLSearchParams(search);
    const explicit = params.get("ui");
    if (explicit === "classic") return "classic";
    if (explicit === "mobile") return "mobile";
  } catch {
    // ignore malformed URLs
  }
  try {
    if (win?.localStorage?.getItem(UI_MODE_STORAGE_KEY) === "classic") {
      return "classic";
    }
  } catch {
    // ignore storage errors
  }
  return "mobile";
}

function ensureMobileStylesheet(rootDocument, href = "./wydm-mobile/styles/wydm_mobile.css") {
  if (!rootDocument?.head) return;
  if (rootDocument.getElementById?.("wydm-mobile-stylesheet")) return;
  const link = rootDocument.createElement("link");
  link.id = "wydm-mobile-stylesheet";
  link.setAttribute("rel", "stylesheet");
  link.setAttribute("href", href);
  rootDocument.head.appendChild(link);
}

export function mountWydMMobileApp({
  rootDocument = globalThis.document,
  targetWindow = globalThis.window,
  bridge: providedBridge = null,
  getModule = null,
  pollIntervalMs = 150,
  fetchImpl = globalThis.fetch,
  onSwitchUiMode = null,
  drawerHostFactory = null,
} = {}) {
  const bridge =
    providedBridge ||
    createWasmGameBridge({
      getModule: typeof getModule === "function" ? getModule : () => null,
      pollIntervalMs,
    });

  ensureMobileStylesheet(rootDocument);

  let root = rootDocument.getElementById?.("wydm-mobile-root");
  if (root) root.remove();
  root = rootDocument.createElement("div");
  root.id = "wydm-mobile-root";
  root.setAttribute("data-ui-mode", "mobile");
  rootDocument.body.appendChild(root);

  let drawerHost = null;
  const openDrawer = (drawerName) => {
    drawerHost?.open?.(drawerName);
  };
  const closeDrawer = () => {
    drawerHost?.close?.();
  };

  const powerSave = createPowerSaveOverlay({ rootDocument, bridge });
  const togglePowerSave = () => {
    if (powerSave.isActive()) powerSave.unlock();
    else powerSave.enter();
  };

  const loginScene = createLoginScene({ rootDocument, bridge });
  const selectCharScene = createSelectCharScene({ rootDocument, bridge });
  const fieldHud = createFieldHud({
    rootDocument,
    bridge,
    fetchImpl,
    onOpenDrawer: openDrawer,
    onTogglePowerSave: togglePowerSave,
  });

  root.appendChild(loginScene.root);
  root.appendChild(selectCharScene.root);
  root.appendChild(fieldHud.root);
  root.appendChild(powerSave.root);

  const hostFactory = typeof drawerHostFactory === "function" ? drawerHostFactory : createDrawerHost;
  drawerHost = hostFactory({
    rootDocument,
    targetWindow,
    bridge,
    fetchImpl,
    onTogglePowerSave: togglePowerSave,
    onSwitchUiMode,
  });
  if (drawerHost?.root) {
    root.appendChild(drawerHost.root);
  }

  const keyMapper = createKeyboardMouseMapper({
    targetWindow,
    bridge,
    isEnabled: () => !powerSave.isActive() && !(drawerHost?.isOpen?.() ?? false),
  });

  let chromeAppliedOnReady = false;
  let wasField = false;
  bridge.setUiChromeMode?.(1);

  function applySnapshot(snapshot) {
    if (!snapshot) return;
    if (snapshot.ready && !chromeAppliedOnReady) {
      chromeAppliedOnReady = true;
      bridge.setUiChromeMode?.(1);
    }

    const scene = String(snapshot.state?.scene || "none").toLowerCase();
    const isField = scene === "field";
    const isSelChar = scene === "selectchar" || scene === "createchar";
    const isLogin = scene === "selectserver" || scene === "login";

    loginScene.root.hidden = !isLogin;
    selectCharScene.root.hidden = !isSelChar;
    fieldHud.root.hidden = !isField;

    if (isLogin) loginScene.render(snapshot);
    if (isSelChar) selectCharScene.render(snapshot);
    if (isField) {
      if (!wasField) {
        fieldHud.refreshLiveOpsFeed?.();
        bridge.sendMailAction?.(0, 0);
      }
      fieldHud.render(snapshot);
      if (powerSave.isActive()) {
        powerSave.render(snapshot);
      }
    } else if (powerSave.isActive()) {
      powerSave.unlock();
    }
    wasField = isField;

    drawerHost?.render?.(snapshot);
  }

  const unsubscribe = bridge.subscribe(applySnapshot);
  applySnapshot(bridge.getSnapshot());

  return {
    bridge,
    root,
    openDrawer,
    closeDrawer,
    togglePowerSave,
    dispose() {
      unsubscribe?.();
      keyMapper.dispose();
      powerSave.dispose();
      loginScene.dispose();
      selectCharScene.dispose();
      fieldHud.dispose();
      drawerHost?.dispose?.();
      if (!providedBridge) {
        bridge.dispose?.();
      }
      root.remove();
    },
  };
}
