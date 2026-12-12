import path from "node:path";
import { fileURLToPath } from "node:url";

import { createAssetCacheBridge } from "./cache_bridge.mjs";

const __dirname = path.dirname(fileURLToPath(import.meta.url));

export const DEFAULT_CLIENT_URL =
  "http://127.0.0.1:8080/?assetMode=tiered";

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
    process.env.OPENWYD_CLIENT_URL || DEFAULT_CLIENT_URL,
  );
  const allowedOrigin = targetUrl.origin;
  const enableDevTools = process.env.OPENWYD_DEVTOOLS === "1";
  const verboseLogs = process.env.OPENWYD_DEBUG_LOGS === "1";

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
  mainWindow.webContents.on("before-input-event", (event, input) => {
    if (input.type !== "keyDown") return;
    const isDevToolsKey =
      input.key === "F12" ||
      ((input.control || input.meta) && input.shift && input.key.toUpperCase() === "I");
    if (isDevToolsKey) {
      event.preventDefault();
      if (mainWindow.webContents.isDevToolsOpened()) {
        mainWindow.webContents.closeDevTools();
      } else {
        mainWindow.webContents.openDevTools({ mode: "detach" });
      }
      return;
    }
    if ((input.control || input.meta) && input.shift && input.key.toUpperCase() === "R") {
      event.preventDefault();
      mainWindow.webContents.reloadIgnoringCache();
    }
  });
  mainWindow.webContents.on("console-message", (_event, level, message, line, sourceId) => {
    // Electron levels: 0=verbose, 1=info, 2=warning, 3=error
    if (verboseLogs || level >= 2) {
      const tag = level >= 3 ? "ERROR" : level === 2 ? "WARN" : "INFO";
      console.error(`[renderer:${tag}] ${message} (${sourceId}:${line})`);
    }
  });
  mainWindow.webContents.on("did-fail-load", (_event, errorCode, errorDescription, validatedURL) => {
    console.error(
      `[openwyd-desktop] load failed (${errorCode} ${errorDescription}) url=${validatedURL}`,
    );
  });
  mainWindow.webContents.on("render-process-gone", (_event, details) => {
    console.error("[openwyd-desktop] renderer process gone:", details);
  });
  app.on("child-process-gone", (_event, details) => {
    console.error("[openwyd-desktop] child process gone:", details);
  });
  if (enableDevTools) {
    mainWindow.webContents.openDevTools({ mode: "detach" });
  }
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
