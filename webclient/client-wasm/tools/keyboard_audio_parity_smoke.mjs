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
const target = new URL(rawUrl);
if (!target.pathname.endsWith("startup_harness.html")) {
  target.pathname = target.pathname.replace(/\/?$/, "/startup_harness.html");
}
target.searchParams.set("mode", "play");
target.searchParams.set("displayMode", "optimized");
target.searchParams.set("state", "0");
target.searchParams.set("fieldMode", "real");
target.searchParams.set("autoboot", "1");
target.searchParams.set("autostart", "1");

const reportPath = path.join(
  repoRoot,
  "webclient/client-wasm/build/reports/keyboard-audio-parity-smoke.json",
);
fs.mkdirSync(path.dirname(reportPath), { recursive: true });

const browser = await chromium.launch(chromiumLaunchOptions({ headless: true }));
const context = await browser.newContext({
  viewport: { width: 1280, height: 720 },
  deviceScaleFactor: 1,
});
await context.setExtraHTTPHeaders({ "Cache-Control": "no-cache", Pragma: "no-cache" });
const page = await context.newPage();

const consoleErrors = [];
page.on("console", (msg) => {
  if (msg.type() === "error") consoleErrors.push(msg.text());
});
page.on("pageerror", (err) => {
  consoleErrors.push(err?.message || String(err));
});

try {
  await page.goto(target.toString(), { waitUntil: "domcontentloaded", timeout: 120000 });
  await page.waitForFunction(
    () =>
      window.Module &&
      typeof window.Module._wyd_d3d9_present_calls === "function" &&
      window.Module._wyd_d3d9_present_calls() >= 2,
    null,
    { timeout: 120000 },
  );

  // Verify keyboard & IME exports exist.
  const before = await page.evaluate(() => {
    const M = window.Module;
    return {
      hasKeyCount: typeof M._wyd_input_key_event_count === "function",
      hasImeCommit: typeof M._wyd_input_ime_commit === "function",
      hasImeCount: typeof M._wyd_input_ime_commit_count === "function",
      hasAudioCtxState: typeof M._wyd_audio_context_state === "function",
      hasAudioMute: typeof M._wyd_audio_set_muted === "function" && typeof M._wyd_audio_muted === "function",
      keyCount: typeof M._wyd_input_key_event_count === "function" ? M._wyd_input_key_event_count() : -1,
      imeCount: typeof M._wyd_input_ime_commit_count === "function" ? M._wyd_input_ime_commit_count() : -1,
    };
  });

  if (!before.hasKeyCount || !before.hasImeCommit || !before.hasImeCount || !before.hasAudioCtxState || !before.hasAudioMute) {
    throw new Error(`Missing required Phase 06 Task 2 WASM exports: ${JSON.stringify(before)}`);
  }

  // Click canvas (user gesture -> unlocks WebAudio) and send keyboard + IME inputs.
  await page.mouse.click(640, 360);
  await page.waitForTimeout(200);

  for (const key of ["w", "a", "s", "d", "1", "Enter"]) {
    await page.keyboard.press(key);
  }

  // Dispatch a compositionend event simulating Portuguese/CJK IME text commit.
  await page.evaluate(() => {
    const el = document.getElementById("textInput") || document.getElementById("canvas") || window;
    const ev = new CompositionEvent("compositionend", { data: "Olá 战士", bubbles: true });
    el.dispatchEvent(ev);
  });
  await page.waitForTimeout(300);

  const after = await page.evaluate(() => {
    const M = window.Module;
    M._wyd_audio_resume();
    M._wyd_audio_set_muted(1);
    const mutedOn = M._wyd_audio_muted();
    M._wyd_audio_set_muted(0);
    const mutedOff = M._wyd_audio_muted();
    return {
      keyCount: M._wyd_input_key_event_count(),
      imeCount: M._wyd_input_ime_commit_count(),
      audioState: M._wyd_audio_context_state(),
      mutedOn,
      mutedOff,
      glErrors: M._wyd_d3d9_gl_error_total(),
    };
  });

  const keyDelta = after.keyCount - before.keyCount;
  const imeDelta = after.imeCount - before.imeCount;
  const report = {
    ok:
      keyDelta >= 6 &&
      imeDelta >= 1 &&
      after.audioState >= 1 &&
      after.mutedOn === 1 &&
      after.mutedOff === 0 &&
      after.glErrors === 0 &&
      consoleErrors.length === 0,
    url: target.toString(),
    before,
    after,
    keyDelta,
    imeDelta,
    consoleErrors,
  };
  fs.writeFileSync(reportPath, JSON.stringify(report, null, 2) + "\n", "utf-8");
  console.log(JSON.stringify(report, null, 2));
  if (!report.ok) {
    process.exitCode = 1;
  }
} finally {
  await browser.close();
}
