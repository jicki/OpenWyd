#!/usr/bin/env node
/**
 * Sync built OpenWyd WASM web runtime + original mobile touch UI into mobile/www
 * for Capacitor Android/iOS packaging.
 */

import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, "../..");
const defaultSrc = path.join(repoRoot, "webclient/client-wasm/build/site");
const fallbackLink = path.join(repoRoot, "webclient/client-wasm/build/link");
const mobileUiSrc = path.join(repoRoot, "webclient/mobile-ui");
const destDir = path.join(repoRoot, "mobile/www");

function copyRecursive(src, dst) {
  fs.mkdirSync(dst, { recursive: true });
  for (const entry of fs.readdirSync(src, { withFileTypes: true })) {
    const s = path.join(src, entry.name);
    const d = path.join(dst, entry.name);
    if (entry.isDirectory()) {
      if (entry.name === "test") continue;
      copyRecursive(s, d);
    } else if (entry.isFile()) {
      fs.copyFileSync(s, d);
    }
  }
}

export function syncMobileWebAssets({ sourceDir = null, targetDir = destDir } = {}) {
  const chosenSrc = sourceDir || (fs.existsSync(defaultSrc) ? defaultSrc : fallbackLink);
  if (!fs.existsSync(chosenSrc)) {
    throw new Error(`No built web runtime found at ${chosenSrc}`);
  }
  fs.rmSync(targetDir, { recursive: true, force: true });
  copyRecursive(chosenSrc, targetDir);
  if (fs.existsSync(mobileUiSrc)) {
    copyRecursive(mobileUiSrc, path.join(targetDir, "mobile-ui"));
  }
  return { sourceDir: chosenSrc, targetDir };
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const res = syncMobileWebAssets();
  console.log(`[mobile-sync] synced ${res.sourceDir} -> ${res.targetDir}`);
}
