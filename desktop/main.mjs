import path from "node:path";
import { fileURLToPath } from "node:url";

import { createAssetCacheBridge } from "./cache_bridge.mjs";

const __dirname = path.dirname(fileURLToPath(import.meta.url));

export function validateClientUrl(rawUrl) {
  let parsed;
  try {
    parsed = new URL(rawUrl);
  } catch {
    throw new RangeError(`Invalid client URL: ${rawUrl}`);
  }
  if (parsed.protocol !== "http:" && parsed.protocol !== "https:") {
    throw new RangeError(`Disallowed client URL scheme: ${parsed.protocol}`);
  }
  return parsed;
}

export function buildMainWindowOptions({
  preloadPath = path.join(__dirname, "preload.cjs"),
  width = 1280,
  height = 720,
} = {}) {
  return {
    width,
    height,
    minWidth: 800,
    minHeight: 600,
    backgroundColor: "#000000",
    autoHideMenuBar: true,
    webPreferences: {
      preload: preloadPath,
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
      webSecurity: true,
      backgroundThrottling: false,
    },
  };
}

function assertAllowedSender(event, allowedOrigin) {
  const senderUrl = event?.senderFrame?.url || "";
  let parsed;
  try {
    parsed = new URL(senderUrl);
  } catch {
    throw new RangeError("Untrusted IPC sender frame");
  }
  if (parsed.origin !== allowedOrigin) {
    throw new RangeError(`IPC sender origin mismatch: ${parsed.origin}`);
  }
}

export async function startElectronApp() {
  const { app, BrowserWindow, ipcMain } = await import("electron");
  const cacheDir = path.join(app.getPath("userData"), "asset-cache");
  const bridge = createAssetCacheBridge({ cacheDir });
  const targetUrl = validateClientUrl(
    process.env.OPENWYD_CLIENT_URL ||
      "http://127.0.0.1:8080/startup_harness.html?mode=play&displayMode=optimized&autoboot=1&autostart=1",
  );
  const allowedOrigin = targetUrl.origin;

  let mainWindow = null;

  ipcMain.handle("openwyd:cache:stats", (event) => {
    assertAllowedSender(event, allowedOrigin);
    return bridge.getCacheStats();
  });
  ipcMain.handle("openwyd:cache:read", (event, payload) => {
    assertAllowedSender(event, allowedOrigin);
    if (!payload || typeof payload !== "object") {
      throw new TypeError("Invalid cache read payload");
    }
    return bridge.readAssetChunk(payload.hash, payload.offset, payload.length);
  });
  ipcMain.handle("openwyd:cache:write", (event, payload) => {
    assertAllowedSender(event, allowedOrigin);
    if (!payload || typeof payload !== "object") {
      throw new TypeError("Invalid cache write payload");
    }
    return bridge.writeAssetChunk(payload.hash, payload.offset, payload.bytes);
  });
  ipcMain.handle("openwyd:window:background-throttle", (event, enabled) => {
    assertAllowedSender(event, allowedOrigin);
    if (mainWindow && !mainWindow.isDestroyed()) {
      mainWindow.webContents.setBackgroundThrottling(Boolean(enabled));
    }
    return Boolean(enabled);
  });

  await app.whenReady();
  mainWindow = new BrowserWindow(buildMainWindowOptions());
  mainWindow.webContents.setWindowOpenHandler(() => ({ action: "deny" }));
  mainWindow.webContents.on("will-navigate", (event, nextUrl) => {
    try {
      const parsed = validateClientUrl(nextUrl);
      if (parsed.origin !== allowedOrigin) event.preventDefault();
    } catch {
      event.preventDefault();
    }
  });
  await mainWindow.loadURL(targetUrl.toString());

  app.on("window-all-closed", () => {
    if (process.platform !== "darwin") app.quit();
  });
}

if (process.versions?.electron) {
  startElectronApp().catch((err) => {
    console.error("[openwyd-desktop] fatal startup error:", err);
    process.exit(1);
  });
}
