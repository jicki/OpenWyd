#!/usr/bin/env node

import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import playwrightPkg from "../../node_modules/playwright/index.js";
import { chromiumLaunchOptions } from "../../tools/playwright_portable_browser.mjs";

const { chromium } = playwrightPkg;
const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../../..");

function collectExistingClientAssetPaths() {
  const baseDir = path.join(repoRoot, "v769ClientRelease");
  const existing = new Set();
  if (!fs.existsSync(baseDir)) return existing;
  const walk = (dir, relPrefix) => {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
      const rel = relPrefix ? `${relPrefix}/${entry.name}` : entry.name;
      if (entry.isDirectory()) {
        walk(path.join(dir, entry.name), rel);
      } else if (entry.isFile()) {
        existing.add(rel.toLowerCase());
      }
    }
  };
  walk(baseDir, "");
  return existing;
}

const TIER0_BROTLI_LIMIT_BYTES = 45 * 1024 * 1024; // 47,185,920 B
const TIER1_BROTLI_LIMIT_BYTES = 65 * 1024 * 1024; // 68,157,440 B

function parseArgs(argv) {
  const map = new Map();
  for (let i = 0; i < argv.length; i += 1) {
    const token = argv[i];
    if (token.startsWith("--")) {
      const next = argv[i + 1];
      if (next !== undefined && !next.startsWith("--")) {
        map.set(token, next);
        i += 1;
      } else {
        map.set(token, "1");
      }
    }
  }
  return map;
}

const args = parseArgs(process.argv.slice(2));
const rawUrl = args.get("--url") || "http://127.0.0.1:8080/";
const account = args.get("--account") || "ADMIN";
const password = args.get("--password") || "admin";
const numericToken = args.get("--numeric-token") || "0000";
const host = args.get("--host") || "tmsrv";
const slot = Number.parseInt(args.get("--slot") || "0", 10);
const timeoutMs = Number.parseInt(args.get("--timeout-ms") || "180000", 10);
const screenshotPath = path.resolve(
  args.get("--screenshot") || "/tmp/opencode/phase10_task3_utf8.png",
);
fs.mkdirSync(path.dirname(screenshotPath), { recursive: true });

function buildTieredUrl(baseUrl) {
  const target = new URL(baseUrl);
  if (!target.pathname.endsWith("startup_harness.html")) {
    target.pathname = target.pathname.replace(/\/?$/, "/startup_harness.html");
  }
  target.searchParams.set("mode", "play");
  target.searchParams.set("assetMode", "tiered");
  target.searchParams.set("state", "7");
  target.searchParams.set("logical", "800x600");
  target.searchParams.set("fit", "actual");
  target.searchParams.set("fieldMode", "real");
  target.searchParams.set("autoboot", "1");
  target.searchParams.set("autostart", "1");
  target.searchParams.set("host", host);
  target.searchParams.set("account", account);
  target.searchParams.set("password", password);
  return target.toString();
}

async function readTelemetry(page) {
  return page.evaluate(() => {
    const M = window.Module || {};
    const call = (name, ...a) => (typeof M[name] === "function" ? M[name](...a) : null);
    const str = (name, ...a) => {
      if (typeof M[name] !== "function" || typeof M.UTF8ToString !== "function") return null;
      const ptr = M[name](...a);
      return ptr ? M.UTF8ToString(ptr >>> 0) : "";
    };
    const failSampleCount = call("_wyd_d3d9_asset_file_open_fail_sample_count") || 0;
    const failSamples = [];
    for (let i = 0; i < Math.min(failSampleCount, 20); i += 1) {
      const sample = str("_wyd_d3d9_asset_file_open_fail_sample", i);
      if (sample) failSamples.push(sample);
    }
    const ts = window.__openwydTieredState || null;
    return {
      runtimeReady: window.__runtimeReady === true,
      gameState: call("_wyd_get_game_state"),
      sceneType: call("_wyd_get_scene_type"),
      selCharCount: call("_wyd_selchar_char_count"),
      fieldInitialized: call("_wyd_field_initialized"),
      fieldHasGround: call("_wyd_field_has_ground"),
      fieldHasMyHuman: call("_wyd_field_has_my_human"),
      glErrorTotal: call("_wyd_d3d9_gl_error_total"),
      drawCalls: call("_wyd_d3d9_draw_calls"),
      texturedDraws: call("_wyd_d3d9_textured_draws"),
      texDecodeFail: call("_wyd_d3d9_tex_decode_fail"),
      assetOpenFailTotal: call("_wyd_d3d9_asset_file_open_fail"),
      assetOpenFailMesh: call("_wyd_d3d9_asset_file_open_fail_mesh"),
      assetOpenFailEnv: call("_wyd_d3d9_asset_file_open_fail_env"),
      assetOpenFailUi: call("_wyd_d3d9_asset_file_open_fail_ui"),
      assetOpenFailTexture: call("_wyd_d3d9_asset_file_open_fail_texture"),
      assetOpenFailSamples: failSamples,
      tieredState: ts
        ? {
            mode: ts.mode,
            manifestReady: ts.manifestReady,
            tier0Ready: ts.tier0Ready,
            tier1Ready: ts.tier1Ready,
            tier2Ready: ts.tier2Ready,
            tier0Bytes: ts.tier0Bytes,
            tier1Bytes: ts.tier1Bytes,
            tier2Bytes: ts.tier2Bytes,
            tier0BrotliBytes: ts.tier0BrotliBytes,
            tier1BrotliBytes: ts.tier1BrotliBytes,
            tier2BrotliBytes: ts.tier2BrotliBytes,
            fieldGateWaiting: ts.fieldGateWaiting,
            activeError: ts.activeError,
          }
        : null,
    };
  });
}

const targetUrl = buildTieredUrl(rawUrl);
const consoleErrors = [];
const failedRequests = [];
const httpErrorResponses = [];
const networkTransfers = [];

const report = {
  ok: false,
  url: targetUrl,
  screenshot: screenshotPath,
  bootTransferBytes: 0,
  bootAssetUrls: [],
  monolithicBundleRequested: false,
  bootSnapshot: null,
  selectCharSnapshot: null,
  fieldSnapshot: null,
  transfersByBundle: {},
  consoleErrors,
  failedRequests,
  httpErrorResponses,
  error: null,
};

const browser = await chromium.launch(
  chromiumLaunchOptions({
    headless: true,
    args: [
      "--enable-webgl",
      "--ignore-gpu-blocklist",
      "--use-angle=swiftshader",
      "--enable-unsafe-swiftshader",
    ],
  }),
);

try {
  const context = await browser.newContext({
    viewport: { width: 800, height: 600 },
  });
  const page = await context.newPage();

  page.on("console", (msg) => {
    if (msg.type() === "error") consoleErrors.push(msg.text());
  });
  page.on("pageerror", (err) => consoleErrors.push(err?.message || String(err)));
  page.on("requestfailed", (req) => {
    const reqUrl = req.url();
    const failureText = req.failure()?.errorText || "unknown";
    // BGM track changes cancel the prior streaming <audio> request cleanly with ERR_ABORTED.
    if (failureText === "net::ERR_ABORTED" && /\/music\/[^/]+\.mp3(?:\?|$)/i.test(reqUrl)) {
      return;
    }
    failedRequests.push({
      url: reqUrl,
      failure: failureText,
    });
  });

  let phase = "boot";
  page.on("response", (res) => {
    const url = res.url();
    const status = res.status();
    const headers = res.headers();
    const contentLength = Number.parseInt(headers["content-length"] || "0", 10) || 0;
    const contentEncoding = headers["content-encoding"] || "identity";
    const entry = {
      phase,
      url,
      status,
      contentEncoding,
      wireBytes: contentLength,
    };
    networkTransfers.push(entry);
    if (status >= 400 && /openwyd_tier|openwyd_assets|tiered_asset_manifest|tmproject_startup/.test(url)) {
      httpErrorResponses.push({ phase, url, status });
    }
    if (/openwyd_assets\.[0-9a-f]+\.(data|js)/.test(url)) {
      report.monolithicBundleRequested = true;
    }
  });

  // 1. Navigate with ?assetMode=tiered and verify Tier 0 boot completes on <= 45 MiB Brotli.
  await page.goto(targetUrl, { waitUntil: "domcontentloaded", timeout: timeoutMs });
  await page.waitForFunction(
    () =>
      window.__runtimeReady === true &&
      window.__openwydTieredState?.tier0Ready === true &&
      window.Module &&
      typeof window.Module._wyd_get_game_state === "function" &&
      window.Module._wyd_get_game_state() === 7,
    null,
    { timeout: timeoutMs },
  );

  report.bootSnapshot = await readTelemetry(page);
  const bootEntries = networkTransfers.filter(
    (t) =>
      t.phase === "boot" &&
      !/openwyd_tier1_armia\./.test(t.url) &&
      !/openwyd_tier2_ondemand\./.test(t.url),
  );
  report.bootTransferBytes = bootEntries.reduce((sum, item) => sum + item.wireBytes, 0);
  report.bootAssetUrls = bootEntries
    .filter((t) => /openwyd_tier|tiered_asset_manifest|tmproject_startup/.test(t.url))
    .map((t) => ({
      path: new URL(t.url).pathname,
      encoding: t.contentEncoding,
      wireBytes: t.wireBytes,
      status: t.status,
    }));

  // 2. Login from SelectServer -> SelectCharacter.
  phase = "selectchar";
  const loginRet = await page.evaluate(() => window.runDummyLogin());
  if (loginRet !== 1) {
    throw new Error(`runDummyLogin() returned ${loginRet}`);
  }
  await page.waitForFunction(
    () =>
      window.Module &&
      typeof window.Module._wyd_get_game_state === "function" &&
      window.Module._wyd_get_game_state() === 5 &&
      typeof window.Module._wyd_selchar_char_count === "function" &&
      window.Module._wyd_selchar_char_count() > 0,
    null,
    { timeout: 30000 },
  );
  report.selectCharSnapshot = await readTelemetry(page);

  // 3. Unlock account lock & enter Armia Field (automatically gated on tier1_armia).
  phase = "field";
  const unlockRet = await page.evaluate(
    (token) => window.Module.ccall("wyd_debug_selectchar_unlock", "number", ["string"], [token]),
    numericToken,
  );
  if (unlockRet !== 1) {
    throw new Error(`wyd_debug_selectchar_unlock returned ${unlockRet}`);
  }
  await page.waitForFunction(
    () =>
      window.Module &&
      typeof window.Module._wyd_debug_selectchar_account_lock === "function" &&
      window.Module._wyd_debug_selectchar_account_lock() === 1,
    null,
    { timeout: 15000 },
  );

  // Reset asset/GL counters right before entering Armia Field so Field-entry telemetry
  // cleanly measures Field + Tier 1 mounts without SelectServer demo cutscene carryover.
  await page.evaluate(() => {
    if (typeof window.Module?._wyd_d3d9_reset_debug_counters === "function") {
      window.Module._wyd_d3d9_reset_debug_counters();
    }
  });

  const enterRet = await page.evaluate(
    (charSlot) => window.Module._wyd_debug_selectchar_enter(charSlot),
    slot,
  );
  if (enterRet !== 1) {
    throw new Error(`_wyd_debug_selectchar_enter(${slot}) returned ${enterRet}`);
  }

  await page.waitForFunction(
    () =>
      window.__openwydTieredState?.tier1Ready === true &&
      window.Module &&
      typeof window.Module._wyd_get_game_state === "function" &&
      window.Module._wyd_get_game_state() === 0 &&
      typeof window.Module._wyd_field_initialized === "function" &&
      window.Module._wyd_field_initialized() === 1 &&
      typeof window.Module._wyd_field_has_ground === "function" &&
      window.Module._wyd_field_has_ground() === 1 &&
      typeof window.Module._wyd_field_has_my_human === "function" &&
      window.Module._wyd_field_has_my_human() === 1,
    null,
    { timeout: 90000 },
  );

  // Let Armia Field render for 2.5 seconds to flush textures & verify zero late errors.
  await page.waitForTimeout(2500);
  report.fieldSnapshot = await readTelemetry(page);

  // 4. Phase 10 Task 3: UTF-8 truncation, dual-encoding, real CJK IME commit ("战士测试"),
  //    and multi-language (ZH / PT / EN) Canvas 2D GDI rasterization checks.
  const utf8Checks = await page.evaluate(() => {
    const M = window.Module || {};
    const hasTruncate = typeof M._wyd_compat_utf8_safe_truncate === "function";
    const hasDecode = typeof M._wyd_compat_decode_text_to_utf8 === "function";
    const hasRasterProbe = typeof M._wyd_compat_rasterize_utf8_probe === "function";
    const hasImeLast = typeof M._wyd_input_ime_last_commit === "function";

    const trunc = (text, maxBytes) => {
      if (!hasTruncate || typeof M.ccall !== "function") return null;
      return M.ccall("wyd_compat_utf8_safe_truncate", "string", ["string", "number"], [text, maxBytes]);
    };

    const truncateResults = {
      zhMax2: trunc("战士测试", 2),
      zhMax5: trunc("战士测试", 5),
      zhMax7: trunc("战士测试", 7),
      zhMax12: trunc("战士测试", 12),
      ptMax3: trunc("Poção", 3),
      ptMax4: trunc("Poção", 4),
      ptMax5: trunc("Poção", 5),
      ptMax7: trunc("Poção", 7),
    };

    let cp1252Decoded = null;
    let mixedCp1252Utf8Decoded = null;
    if (hasDecode && typeof M._malloc === "function" && typeof M._free === "function") {
      const decodeRaw = (bytes) => {
        const buf = new Uint8Array(bytes.length + 1);
        buf.set(bytes, 0);
        const ptr = M._malloc(buf.length);
        M.HEAPU8.set(buf, ptr);
        const outPtr = M._wyd_compat_decode_text_to_utf8(ptr, bytes.length);
        const out = outPtr ? M.UTF8ToString(outPtr >>> 0) : "";
        M._free(ptr);
        return out;
      };
      // Legacy CP-1252 "Poção" = [0x50, 0x6F, 0xE7, 0xE3, 0x6F]
      cp1252Decoded = decodeRaw([0x50, 0x6f, 0xe7, 0xe3, 0x6f]);
      // Mixed CP-1252 "Poção: " + UTF-8 "战士"
      mixedCp1252Utf8Decoded = decodeRaw([
        0x50, 0x6f, 0xe7, 0xe3, 0x6f, 0x3a, 0x20,
        0xe6, 0x88, 0x98, 0xe5, 0xa3, 0xab,
      ]);
    }

    const probeText = (text) => {
      if (!hasRasterProbe || typeof M.ccall !== "function") return null;
      const litPixels = M.ccall("wyd_compat_rasterize_utf8_probe", "number", ["string", "number"], [text, 14]);
      const width =
        typeof M._wyd_compat_rasterize_probe_width === "function"
          ? M._wyd_compat_rasterize_probe_width()
          : -1;
      const height =
        typeof M._wyd_compat_rasterize_probe_height === "function"
          ? M._wyd_compat_rasterize_probe_height()
          : -1;
      const hash =
        typeof M._wyd_compat_rasterize_probe_hash === "function"
          ? M._wyd_compat_rasterize_probe_hash() >>> 0
          : 0;
      return { text, width, height, litPixels, hash };
    };

    const probeAtlasReuse = (firstText, secondText) => {
      if (typeof M._wyd_compat_rasterize_atlas_reuse_probe !== "function" || typeof M.ccall !== "function") {
        return null;
      }
      const ghostPixels = M.ccall(
        "wyd_compat_rasterize_atlas_reuse_probe",
        "number",
        ["string", "string", "number"],
        [firstText, secondText, 14],
      );
      return {
        firstWidth: M._wyd_compat_atlas_reuse_first_width(),
        secondWidth: M._wyd_compat_atlas_reuse_second_width(),
        firstLit: M._wyd_compat_atlas_reuse_first_lit(),
        secondLit: M._wyd_compat_atlas_reuse_second_lit(),
        ghostPixels,
        exactMatch: M._wyd_compat_atlas_reuse_exact_match(),
      };
    };

    const rasterProbes = {
      zh: probeText("战士测试"),
      pt: probeText("Poção de Força"),
      en: probeText("Warrior Test"),
      qmark: probeText("????"),
    };
    const atlasReuseOptimized = probeAtlasReuse("战士测试属性强化转移", "战");

    return {
      exportsPresent: {
        hasTruncate,
        hasDecode,
        hasRasterProbe,
        hasImeLast,
        hasAtlasReuse: typeof M._wyd_compat_rasterize_atlas_reuse_probe === "function",
      },
      truncateResults,
      cp1252Decoded,
      mixedCp1252Utf8Decoded,
      rasterProbes,
      atlasReuseOptimized,
    };
  });

  // Exercise real IME commit ("战士测试") into the Armia Field chat box.
  const imeBefore = await page.evaluate(() => {
    const M = window.Module || {};
    return {
      imeCount: typeof M._wyd_input_ime_commit_count === "function" ? M._wyd_input_ime_commit_count() : -1,
      textInputActive: typeof M._wyd_text_input_active === "function" ? M._wyd_text_input_active() : 0,
    };
  });

  // Click canvas and press Enter to open Armia Field chat edit box.
  await page.mouse.click(400, 300);
  await page.waitForTimeout(150);
  await page.keyboard.press("Enter");
  await page.waitForTimeout(250);

  // Dispatch real IME compositionend for "战士测试" on #wyd-text-input.
  await page.evaluate(() => {
    const el = document.getElementById("wyd-text-input") || document.getElementById("canvas") || window;
    el.dispatchEvent(new CompositionEvent("compositionstart", { data: "", bubbles: true }));
    el.dispatchEvent(new CompositionEvent("compositionend", { data: "战士测试", bubbles: true }));
  });
  await page.waitForTimeout(400);

  const imeAfter = await page.evaluate(() => {
    const M = window.Module || {};
    const readStr = (fn) => {
      if (typeof M[fn] !== "function" || typeof M.UTF8ToString !== "function") return null;
      const p = M[fn]();
      return p ? M.UTF8ToString(p >>> 0) : "";
    };
    return {
      imeCount: typeof M._wyd_input_ime_commit_count === "function" ? M._wyd_input_ime_commit_count() : -1,
      imeLastCommit: readStr("_wyd_input_ime_last_commit"),
      textInputActive: typeof M._wyd_text_input_active === "function" ? M._wyd_text_input_active() : 0,
      textInputValue: readStr("_wyd_text_input_value"),
      glErrorTotal: typeof M._wyd_d3d9_gl_error_total === "function" ? M._wyd_d3d9_gl_error_total() : -1,
    };
  });

  report.utf8Checks = {
    ...utf8Checks,
    imeBefore,
    imeAfter,
  };

  await page.locator("#canvas").screenshot({ path: screenshotPath });

  // Verify full-buffer ASCII input does NOT split a trailing 3-byte UTF-8 character
  // in SEditableText::OnCharEvent: reset chat box, enter 'a' (1 byte) + 20 x "战"
  // so the 46-byte buffer fills to exact capacity ending on an odd count (15) of
  // 3-byte CJK glyphs ("a" + 15*"战" = 46 bytes), then press 'x' repeatedly.
  await page.keyboard.press("Escape");
  await page.waitForTimeout(100);
  await page.keyboard.press("Enter");
  await page.waitForTimeout(150);
  await page.keyboard.press("a");
  await page.waitForTimeout(80);
  await page.evaluate(() => {
    const el = document.getElementById("wyd-text-input") || document.getElementById("canvas") || window;
    const filler = "战".repeat(20);
    el.dispatchEvent(new CompositionEvent("compositionstart", { data: "", bubbles: true }));
    el.dispatchEvent(new CompositionEvent("compositionend", { data: filler, bubbles: true }));
  });
  await page.waitForTimeout(150);
  const fullBefore = await page.evaluate(() => {
    const M = window.Module || {};
    const ptr = typeof M._wyd_text_input_value === "function" ? M._wyd_text_input_value() : 0;
    const val = ptr && typeof M.UTF8ToString === "function" ? M.UTF8ToString(ptr >>> 0) : "";
    return { val, byteLen: new TextEncoder().encode(val).length };
  });
  // Press ASCII keys multiple times at exact 46-byte capacity ending on a 3-byte CJK glyph.
  for (let i = 0; i < 4; i += 1) {
    await page.keyboard.press("x");
    await page.waitForTimeout(40);
  }
  const fullAfter = await page.evaluate(() => {
    const M = window.Module || {};
    const ptr = typeof M._wyd_text_input_value === "function" ? M._wyd_text_input_value() : 0;
    const val = ptr && typeof M.UTF8ToString === "function" ? M.UTF8ToString(ptr >>> 0) : "";
    return {
      val,
      byteLen: new TextEncoder().encode(val).length,
      hasReplacementChar: val.includes("\uFFFD"),
    };
  });
  report.utf8Checks.fullBufferAsciiGuard = { before: fullBefore, after: fullAfter };

  // Also verify tier2_ondemand completes silent background mount cleanly (fail if timeout or error).
  let tier2Completed = false;
  try {
    await page.waitForFunction(
      () =>
        window.__openwydTieredState?.tier2Ready === true ||
        Boolean(window.__openwydTieredState?.activeError),
      null,
      { timeout: 45000 },
    );
    tier2Completed = true;
  } catch (err) {
    report.tier2WaitError = err?.message || String(err);
  }
  report.finalTieredState = await page.evaluate(() => {
    const ts = window.__openwydTieredState;
    return ts
      ? {
          mode: ts.mode,
          tier0Ready: ts.tier0Ready,
          tier1Ready: ts.tier1Ready,
          tier2Ready: ts.tier2Ready,
          activeError: ts.activeError,
        }
      : null;
  });

  // 5. Verify Legacy 800x600 mode (displayMode=legacy): CJK rasterization + atlas reuse
  //    (wide CJK followed by narrower CJK on the SAME DIB -> zero ghosting + glErrorTotal === 0).
  const legacyConsoleErrors = [];
  const legacyPage = await context.newPage();
  legacyPage.on("console", (msg) => {
    if (msg.type() === "error") legacyConsoleErrors.push(msg.text());
  });
  legacyPage.on("pageerror", (err) => legacyConsoleErrors.push(err?.message || String(err)));
  const legacyUrl = new URL(targetUrl);
  legacyUrl.searchParams.set("displayMode", "legacy");
  await legacyPage.goto(legacyUrl.toString(), { waitUntil: "domcontentloaded", timeout: timeoutMs });
  await legacyPage.waitForFunction(
    () =>
      window.__runtimeReady === true &&
      window.__openwydTieredState?.tier0Ready === true &&
      window.Module &&
      typeof window.Module._wyd_get_game_state === "function" &&
      window.Module._wyd_get_game_state() === 7,
    null,
    { timeout: timeoutMs },
  );
  await legacyPage.waitForTimeout(300);
  const legacyChecks = await legacyPage.evaluate(() => {
    const M = window.Module || {};
    const optimizedViewEnabled =
      typeof M._wyd_optimized_view_enabled === "function" ? M._wyd_optimized_view_enabled() : -1;
    const probeText = (text) => {
      const litPixels = M.ccall("wyd_compat_rasterize_utf8_probe", "number", ["string", "number"], [text, 14]);
      return {
        text,
        width: M._wyd_compat_rasterize_probe_width(),
        height: M._wyd_compat_rasterize_probe_height(),
        litPixels,
        hash: M._wyd_compat_rasterize_probe_hash() >>> 0,
      };
    };
    const zh = probeText("战士测试");
    const pt = probeText("Poção de Força");
    const en = probeText("Warrior Test");
    const qmark = probeText("????");
    const ghostPixels = M.ccall(
      "wyd_compat_rasterize_atlas_reuse_probe",
      "number",
      ["string", "string", "number"],
      ["战士测试属性强化转移", "战", 14],
    );
    return {
      optimizedViewEnabled,
      glErrorTotal: typeof M._wyd_d3d9_gl_error_total === "function" ? M._wyd_d3d9_gl_error_total() : -1,
      rasterProbes: { zh, pt, en, qmark },
      atlasReuse: {
        firstWidth: M._wyd_compat_atlas_reuse_first_width(),
        secondWidth: M._wyd_compat_atlas_reuse_second_width(),
        firstLit: M._wyd_compat_atlas_reuse_first_lit(),
        secondLit: M._wyd_compat_atlas_reuse_second_lit(),
        ghostPixels,
        exactMatch: M._wyd_compat_atlas_reuse_exact_match(),
      },
    };
  });
  await legacyPage.close();
  report.legacyChecks = { ...legacyChecks, consoleErrors: legacyConsoleErrors };

  const capturedFailedRequests = [...failedRequests];
  const capturedHttpErrors = [...httpErrorResponses];
  report.failedRequests = capturedFailedRequests;
  report.httpErrorResponses = capturedHttpErrors;

  for (const t of networkTransfers) {
    const pathname = new URL(t.url).pathname;
    if (/openwyd_tier|tiered_asset_manifest|tmproject_startup/.test(pathname)) {
      report.transfersByBundle[pathname] = {
        phase: t.phase,
        status: t.status,
        encoding: t.contentEncoding,
        wireBytes: t.wireBytes,
      };
    }
  }

  const tsBoot = report.bootSnapshot?.tieredState;
  const tsField = report.fieldSnapshot?.tieredState;
  const bootWithinBudget =
    report.bootTransferBytes > 0 &&
    report.bootTransferBytes <= TIER0_BROTLI_LIMIT_BYTES &&
    (tsBoot?.tier0BrotliBytes || 0) > 0 &&
    (tsBoot?.tier0BrotliBytes || 0) <= TIER0_BROTLI_LIMIT_BYTES;
  const tier1WithinBudget =
    tsField?.tier1Ready === true &&
    (tsField?.tier1BrotliBytes || 0) > 0 &&
    (tsField?.tier1BrotliBytes || 0) <= TIER1_BROTLI_LIMIT_BYTES;
  // Verify zero EXISTING non-sound client assets failed to open during Armia Field entry.
  // (Upstream v769ClientRelease omits a few legacy references such as mesh/abox01.msa and mesh/bird0101.wys even in full mode.)
  const existingClientAssets = collectExistingClientAssetPaths();
  const missingExistingAssets = (report.fieldSnapshot?.assetOpenFailSamples || [])
    .map((sample) => sample.replace(/\/+/g, "/").replace(/^\//, "").toLowerCase())
    .filter((norm) => !norm.startsWith("sound/") && existingClientAssets.has(norm));
  report.missingExistingFieldAssets = missingExistingAssets;
  const zeroAssetMissing =
    (report.fieldSnapshot?.assetOpenFailEnv || 0) === 0 &&
    (report.fieldSnapshot?.assetOpenFailUi || 0) === 0 &&
    missingExistingAssets.length === 0;

  const tr = report.utf8Checks?.truncateResults || {};
  const utf8TruncateOk =
    tr.zhMax2 === "" &&
    tr.zhMax5 === "战" &&
    tr.zhMax7 === "战士" &&
    tr.zhMax12 === "战士测试" &&
    tr.ptMax3 === "Po" &&
    tr.ptMax4 === "Poç" &&
    tr.ptMax5 === "Poç" &&
    tr.ptMax7 === "Poção";
  const cp1252DecodeOk =
    report.utf8Checks?.cp1252Decoded === "Poção" &&
    report.utf8Checks?.mixedCp1252Utf8Decoded === "Poção: 战士";
  const rp = report.utf8Checks?.rasterProbes || {};
  const arOpt = report.utf8Checks?.atlasReuseOptimized || {};
  const rasterProbesOk =
    Boolean(rp.zh && rp.pt && rp.en && rp.qmark) &&
    rp.zh.width > 0 &&
    rp.zh.litPixels > 0 &&
    rp.zh.hash !== 0 &&
    rp.zh.hash !== rp.qmark.hash &&
    rp.pt.width > 0 &&
    rp.pt.litPixels > 0 &&
    rp.pt.hash !== 0 &&
    rp.pt.hash !== rp.qmark.hash &&
    rp.en.width > 0 &&
    rp.en.litPixels > 0 &&
    rp.en.hash !== 0 &&
    rp.en.hash !== rp.qmark.hash &&
    rp.zh.hash !== rp.pt.hash &&
    rp.zh.hash !== rp.en.hash &&
    rp.pt.hash !== rp.en.hash &&
    arOpt.firstWidth > arOpt.secondWidth &&
    arOpt.secondWidth > 0 &&
    arOpt.firstLit > arOpt.secondLit &&
    arOpt.secondLit > 0 &&
    arOpt.ghostPixels === 0 &&
    arOpt.exactMatch === 1;
  const fbg = report.utf8Checks?.fullBufferAsciiGuard || {};
  const fullBufferAsciiGuardOk =
    Boolean(fbg.before && fbg.after) &&
    fbg.before.byteLen === 46 &&
    fbg.before.val.endsWith("战") &&
    fbg.after.hasReplacementChar === false &&
    fbg.after.val === fbg.before.val &&
    fbg.after.byteLen === 46;
  const lc = report.legacyChecks || {};
  const lrp = lc.rasterProbes || {};
  const lar = lc.atlasReuse || {};
  const legacyCjkAtlasOk =
    lc.optimizedViewEnabled === 0 &&
    lc.glErrorTotal === 0 &&
    Array.isArray(lc.consoleErrors) &&
    lc.consoleErrors.length === 0 &&
    Boolean(lrp.zh && lrp.pt && lrp.en && lrp.qmark) &&
    lrp.zh.width > 0 &&
    lrp.zh.litPixels > 0 &&
    lrp.zh.hash !== lrp.qmark.hash &&
    lrp.pt.width > 0 &&
    lrp.pt.litPixels > 0 &&
    lrp.en.width > 0 &&
    lrp.en.litPixels > 0 &&
    lar.firstWidth > lar.secondWidth &&
    lar.secondWidth > 0 &&
    lar.firstLit > lar.secondLit &&
    lar.secondLit > 0 &&
    lar.ghostPixels === 0 &&
    lar.exactMatch === 1;
  const imeCommitOk =
    (report.utf8Checks?.imeAfter?.imeCount || 0) >=
      (report.utf8Checks?.imeBefore?.imeCount || 0) + 1 &&
    report.utf8Checks?.imeAfter?.imeLastCommit === "战士测试" &&
    report.utf8Checks?.imeAfter?.textInputActive === 1 &&
    report.utf8Checks?.imeAfter?.textInputValue === "战士测试" &&
    report.utf8Checks?.imeAfter?.glErrorTotal === 0;
  report.utf8Summary = {
    utf8TruncateOk,
    cp1252DecodeOk,
    rasterProbesOk,
    imeCommitOk,
    fullBufferAsciiGuardOk,
    legacyCjkAtlasOk,
  };

  report.ok =
    !report.monolithicBundleRequested &&
    tsBoot?.mode === "tiered" &&
    tsBoot?.tier0Ready === true &&
    tsBoot?.activeError === null &&
    bootWithinBudget &&
    tier1WithinBudget &&
    report.fieldSnapshot?.gameState === 0 &&
    report.fieldSnapshot?.fieldInitialized === 1 &&
    report.fieldSnapshot?.fieldHasGround === 1 &&
    report.fieldSnapshot?.fieldHasMyHuman === 1 &&
    report.fieldSnapshot?.glErrorTotal === 0 &&
    (report.fieldSnapshot?.texturedDraws || 0) > 0 &&
    zeroAssetMissing &&
    tsField?.activeError === null &&
    utf8TruncateOk &&
    cp1252DecodeOk &&
    rasterProbesOk &&
    imeCommitOk &&
    fullBufferAsciiGuardOk &&
    legacyCjkAtlasOk &&
    tier2Completed &&
    report.finalTieredState?.tier2Ready === true &&
    report.finalTieredState?.activeError === null &&
    consoleErrors.length === 0 &&
    capturedFailedRequests.length === 0 &&
    capturedHttpErrors.length === 0;

  await context.close();
} catch (error) {
  report.error = error?.message || String(error);
} finally {
  await browser.close();
}

console.log(JSON.stringify(report, null, 2));
process.exit(report.ok ? 0 : 1);
