"use strict";

const { contextBridge, ipcRenderer } = require("electron");

// Sandboxed Electron renderers require CommonJS preload scripts.
// Strictly expose only allowlisted OpenWyd desktop bridge methods into window.openwydDesktop.
contextBridge.exposeInMainWorld("openwydDesktop", Object.freeze({
  getCacheStats() {
    return ipcRenderer.invoke("openwyd:cache:stats");
  },
  readAssetChunk(hash, offset, length) {
    return ipcRenderer.invoke("openwyd:cache:read", { hash, offset, length });
  },
  writeAssetChunk(hash, offset, bytes) {
    return ipcRenderer.invoke("openwyd:cache:write", { hash, offset, bytes });
  },
  setBackgroundThrottle(enabled) {
    return ipcRenderer.invoke("openwyd:window:background-throttle", Boolean(enabled));
  },
}));
