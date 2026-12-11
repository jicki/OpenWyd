#!/usr/bin/env node

import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import playwrightPkg from "../../node_modules/playwright/index.js";
import { chromiumLaunchOptions } from "../../tools/playwright_portable_browser.mjs";

const { chromium } = playwrightPkg;
const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../../..");

function parseArgs(argv) {
  let url = "http://127.0.0.1:8080/startup_harness.html";
  for (let i = 0; i < argv.length; i += 1) {
    if (argv[i] === "--url" && argv[i + 1]) {
      url = argv[i + 1];
      i += 1;
    } else if (!argv[i].startsWith("--")) {
      url = argv[i];
    }
  }
  return { url };
}

const { url: rawUrl } = parseArgs(process.argv.slice(2));
const reportsDir = path.join(repoRoot, "webclient/client-wasm/build/reports");
fs.mkdirSync(reportsDir, { recursive: true });

function buildHarnessUrl(extraParams = {}) {
  const u = new URL(rawUrl);
  if (!u.pathname.endsWith("startup_harness.html")) {
    u.pathname = u.pathname.replace(/\/?$/, "/startup_harness.html");
  }
  u.searchParams.set("mode", "play");
  u.searchParams.set("displayMode", "optimized");
  u.searchParams.set("state", "0");
  u.searchParams.set("fieldMode", "real");
  u.searchParams.set("autoboot", "1");
  u.searchParams.set("autostart", "1");
  for (const [k, v] of Object.entries(extraParams)) {
    u.searchParams.set(k, v);
  }
  return u.toString();
}

const browser = await chromium.launch(chromiumLaunchOptions({ headless: true }));

try {
  // 1. Desktop 1280x720 verification
  const desktopCtx = await browser.newContext({
    viewport: { width: 1280, height: 720 },
    deviceScaleFactor: 1,
  });
  await desktopCtx.setExtraHTTPHeaders({ "Cache-Control": "no-cache", Pragma: "no-cache" });
  const desktopPage = await desktopCtx.newPage();
  const desktopErrors = [];
  desktopPage.on("console", (m) => { if (m.type() === "error") desktopErrors.push(m.text()); });
  desktopPage.on("pageerror", (e) => desktopErrors.push(e?.message || String(e)));

  await desktopPage.goto(buildHarnessUrl({ touch: "0" }), { waitUntil: "domcontentloaded", timeout: 120000 });
  await desktopPage.waitForFunction(
    () => window.Module && typeof window.Module._wyd_d3d9_present_calls === "function" && window.Module._wyd_d3d9_present_calls() >= 2,
    null,
    { timeout: 120000 },
  );
  const desktopShot = path.join(reportsDir, "phase06-desktop-1280x720.png");
  await desktopPage.screenshot({ path: desktopShot });
  const desktopStats = await desktopPage.evaluate(() => ({
    glErrors: window.Module._wyd_d3d9_gl_error_total(),
    webgl2: window.Module._wyd_d3d9_is_webgl2(),
    mobileHudMounted: Boolean(document.getElementById("openwyd-mobile-hud")),
    hasReconnectApi: typeof window.Module._wyd_network_notify_disconnect === "function" &&
      typeof window.Module._wyd_network_notify_connected === "function" &&
      typeof window.Module._wyd_network_backoff_ms === "function",
  }));
  await desktopCtx.close();

  if (!desktopStats.hasReconnectApi) {
    throw new Error(`Missing WS reconnect state machine exports: ${JSON.stringify(desktopStats)}`);
  }

  // 2. Mobile landscape 915x412 (?touch=1) + preset switch + disconnect/reconnect banner
  const mobileCtx = await browser.newContext({
    viewport: { width: 915, height: 412 },
    deviceScaleFactor: 2,
    hasTouch: true,
    isMobile: true,
  });
  await mobileCtx.setExtraHTTPHeaders({ "Cache-Control": "no-cache", Pragma: "no-cache" });
  const mobilePage = await mobileCtx.newPage();
  const mobileErrors = [];
  mobilePage.on("console", (m) => { if (m.type() === "error") mobileErrors.push(m.text()); });
  mobilePage.on("pageerror", (e) => mobileErrors.push(e?.message || String(e)));

  await mobilePage.goto(buildHarnessUrl({ touch: "1" }), { waitUntil: "domcontentloaded", timeout: 120000 });
  await mobilePage.waitForFunction(
    () => window.Module && typeof window.Module._wyd_d3d9_present_calls === "function" && window.Module._wyd_d3d9_present_calls() >= 2,
    null,
    { timeout: 120000 },
  );
  await mobilePage.waitForSelector("#openwyd-mobile-hud", { timeout: 15000 });

  // Switch skill presets P1 -> P2 -> P3 via touch HUD and verify zero mouse event leakage into 3D scene.
  const mouseBeforeHud = await mobilePage.evaluate(() => window.Module._wyd_input_mouse_event_count());
  await mobilePage.locator('[data-testid="mobile-preset-1"]').dispatchEvent("pointerdown", { pointerId: 11 });
  const presetAfter1 = await mobilePage.evaluate(() => window.openwydMobileHud.wheel.getActivePresetIndex());
  await mobilePage.locator('[data-testid="mobile-preset-2"]').dispatchEvent("pointerdown", { pointerId: 12 });
  const presetAfter2 = await mobilePage.evaluate(() => window.openwydMobileHud.wheel.getActivePresetIndex());
  await mobilePage.locator('[data-testid="mobile-skill-0"]').dispatchEvent("mousedown", { button: 0 });
  await mobilePage.locator('[data-testid="mobile-skill-0"]').dispatchEvent("mouseup", { button: 0 });
  const mouseAfterHud = await mobilePage.evaluate(() => window.Module._wyd_input_mouse_event_count());
  const hudMouseLeak = mouseAfterHud - mouseBeforeHud;

  // Trigger simulated WebSocket disconnect -> verify exponential backoff & visible reconnect banner -> then recover.
  const reconnectFlow = await mobilePage.evaluate(() => {
    const M = window.Module;
    const b1 = M._wyd_network_notify_disconnect();
    const b2 = M._wyd_network_notify_disconnect();
    const banner = document.getElementById("openwyd-network-banner");
    const visibleOnDrop = Boolean(banner && banner.classList.contains("is-visible"));
    const bannerText = banner ? banner.textContent : "";
    M._wyd_network_notify_connected();
    const visibleAfterRecover = Boolean(banner && banner.classList.contains("is-visible"));
    const attemptsAfterRecover = M._wyd_network_reconnect_attempts();
    return {
      b1,
      b2,
      visibleOnDrop,
      bannerText,
      visibleAfterRecover,
      attemptsAfterRecover,
      glErrors: M._wyd_d3d9_gl_error_total(),
    };
  });

  const mobileShot = path.join(reportsDir, "phase06-mobile-915x412.png");
  await mobilePage.screenshot({ path: mobileShot });
  await mobileCtx.close();

  const report = {
    ok:
      desktopStats.glErrors === 0 &&
      desktopStats.webgl2 === 1 &&
      desktopStats.mobileHudMounted === false &&
      desktopErrors.length === 0 &&
      presetAfter1 === 1 &&
      presetAfter2 === 2 &&
      hudMouseLeak === 0 &&
      reconnectFlow.b1 >= 500 &&
      reconnectFlow.b2 > reconnectFlow.b1 &&
      reconnectFlow.visibleOnDrop === true &&
      reconnectFlow.visibleAfterRecover === false &&
      reconnectFlow.attemptsAfterRecover === 0 &&
      reconnectFlow.glErrors === 0 &&
      mobileErrors.length === 0,
    desktopStats,
    desktopErrors,
    desktopShot,
    mobile: {
      presetAfter1,
      presetAfter2,
      hudMouseLeak,
      reconnectFlow,
      mobileErrors,
      mobileShot,
    },
  };

  const reportPath = path.join(reportsDir, "mobile-and-desktop-e2e-smoke.json");
  fs.writeFileSync(reportPath, JSON.stringify(report, null, 2) + "\n", "utf-8");
  console.log(JSON.stringify(report, null, 2));
  if (!report.ok) {
    process.exitCode = 1;
  }
} finally {
  await browser.close();
}
