import path from "node:path";
import { fileURLToPath } from "node:url";

import { createAssetCacheBridge } from "./cache_bridge.mjs";

const __dirname = path.dirname(fileURLToPath(import.meta.url));

export function buildMainWindowOptions({
  preloadPath = path.join(__dirname, "preload.mjs"),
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

export async function startElectronApp() {
  const { app, BrowserWindow, ipcMain } = await import("electron");
  const cacheDir = path.join(app.getPath("userData"), "asset-cache");
  const bridge = createAssetCacheBridge({ cacheDir });
  const targetUrl =
    process.env.OPENWYD_CLIENT_URL ||
    "http://127.0.0.1:8080/startup_harness.html?mode=play&displayMode=optimized&autoboot=1&autostart=1";

  let mainWindow = null;

  ipcMain.handle("openwyd:cache:stats", () => bridge.getCacheStats());
  ipcMain.handle("openwyd:cache:read", (_event, { hash, offset, length }) =>
    bridge.readAssetChunk(hash, offset, length),
  );
  ipcMain.handle("openwyd:cache:write", (_event, { hash, offset, bytes }) =>
    bridge.writeAssetChunk(hash, offset, bytes),
  );
  ipcMain.handle("openwyd:window:background-throttle", (_event, enabled) => {
    if (mainWindow && !mainWindow.isDestroyed()) {
      mainWindow.webContents.setBackgroundThrottling(Boolean(enabled));
    }
    return Boolean(enabled);
  });

  await app.whenReady();
  mainWindow = new BrowserWindow(buildMainWindowOptions());
  await mainWindow.loadURL(targetUrl);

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
