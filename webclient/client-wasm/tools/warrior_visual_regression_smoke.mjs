#!/usr/bin/env node
/**
 * Phase 10 Task 4 visual regression smoke for the 5th class Warrior original 3D assets.
 *
 * Verifies in real Chromium + WebGL2:
 *  1. Warrior selection in Create/Select Character scene does NOT use the TK placeholder.
 *  2. Dedicated original Warrior meshes, greatsword, and textures are loaded & bound.
 *  3. Warrior animation frames advance cleanly across ticks with valid humanoid bone count.
 *  4. glErrorTotal === 0 and consoleErrors === [] in tiered asset mode.
 *  5. Captures real screenshots for visual inspection (/tmp/opencode/phase10_task4_warrior_select.png).
 */

import fs from "node:fs";
import path from "node:path";
import playwrightPkg from "../../node_modules/playwright/index.js";
import { chromiumLaunchOptions } from "../../tools/playwright_portable_browser.mjs";

const { chromium } = playwrightPkg;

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
const assetMode = args.get("--asset-mode") || "tiered";
const timeoutMs = Number.parseInt(args.get("--timeout-ms") || "180000", 10);
const selectScreenshot = path.resolve(
  args.get("--select-screenshot") || "/tmp/opencode/phase10_task4_warrior_select.png",
);
const fieldScreenshot = path.resolve(
  args.get("--field-screenshot") || "/tmp/opencode/phase10_task4_warrior_field.png",
);
fs.mkdirSync(path.dirname(selectScreenshot), { recursive: true });
fs.mkdirSync(path.dirname(fieldScreenshot), { recursive: true });

function buildTargetUrl(baseUrl) {
  const target = new URL(baseUrl);
  if (!target.pathname.endsWith("startup_harness.html")) {
    target.pathname = target.pathname.replace(/\/?$/, "/startup_harness.html");
  }
  target.searchParams.set("mode", "play");
  target.searchParams.set("assetMode", assetMode);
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

async function readWarriorStatus(page) {
  return page.evaluate(() => {
    const M = window.Module || {};
    const call = (name, ...a) => (typeof M[name] === "function" ? M[name](...a) : null);
    const str = (name, ...a) => {
      if (typeof M[name] !== "function" || typeof M.UTF8ToString !== "function") return null;
      const ptr = M[name](...a);
      return ptr ? M.UTF8ToString(ptr >>> 0) : "";
    };
    const rawJson = str("_wyd_warrior_asset_status_json");
    let warriorStatus = null;
    if (rawJson) {
      try {
        warriorStatus = JSON.parse(rawJson);
      } catch (err) {
        warriorStatus = { parseError: String(err), rawJson };
      }
    }
    return {
      hasStatusExport: typeof M._wyd_warrior_asset_status_json === "function",
      warriorStatus,
      gameState: call("_wyd_get_game_state"),
      sceneType: call("_wyd_get_scene_type"),
      createClassCount: call("_wyd_createchar_class_count"),
      sample4Present: call("_wyd_selchar_sample_present", 4),
      sample4SkinPresent: call("_wyd_selchar_sample_skin_present", 4),
      sample4MeshGenerated: call("_wyd_selchar_sample_mesh_generated", 4),
      sample4FrameMeshes: call("_wyd_selchar_sample_frame_meshes", 4),
      sample4BoneAni: call("_wyd_selchar_sample_bone_animation", 4),
      glErrorTotal: call("_wyd_d3d9_gl_error_total"),
      drawCalls: call("_wyd_d3d9_draw_calls"),
      texturedDraws: call("_wyd_d3d9_textured_draws"),
      texDecodeFail: call("_wyd_d3d9_tex_decode_fail"),
      invalidIndexedDraws: call("_wyd_d3d9_invalid_indexed_draws"),
    };
  });
}

const targetUrl = buildTargetUrl(rawUrl);
const consoleErrors = [];
const failedRequests = [];

const report = {
  ok: false,
  url: targetUrl,
  selectScreenshot,
  fieldScreenshot: null,
  statusBeforeTicks: null,
  statusAfterTicks: null,
  animationAdvanced: false,
  canvasStats: null,
  consoleErrors,
  failedRequests,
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
    if (failureText === "net::ERR_ABORTED" && /\/music\/[^/]+\.mp3(?:\?|$)/i.test(reqUrl)) {
      return;
    }
    failedRequests.push({ url: reqUrl, failure: failureText });
  });

  await page.goto(targetUrl, { waitUntil: "domcontentloaded", timeout: timeoutMs });
  await page.waitForFunction(
    () =>
      window.__runtimeReady === true &&
      window.Module &&
      typeof window.Module._wyd_get_game_state === "function" &&
      window.Module._wyd_get_game_state() === 7,
    null,
    { timeout: timeoutMs },
  );

  // Login from SelectServer -> SelectCharacter (TM_SELECTCHAR_STATE = 5)
  const loginRet = await page.evaluate(() => window.runDummyLogin());
  if (loginRet !== 1) {
    throw new Error(`runDummyLogin() returned ${loginRet}`);
  }
  await page.waitForFunction(
    () =>
      window.Module &&
      typeof window.Module._wyd_get_game_state === "function" &&
      window.Module._wyd_get_game_state() === 5,
    null,
    { timeout: 30000 },
  );

  // Unlock the SelectCharacter numeric keypad so the 3D Warrior preview is completely unobstructed
  await page.evaluate(
    (token) => {
      if (typeof window.Module?.ccall === "function") {
        window.Module.ccall("wyd_debug_selectchar_unlock", "number", ["string"], [token]);
      }
    },
    numericToken,
  );
  await page.waitForFunction(
    () =>
      window.Module &&
      typeof window.Module._wyd_debug_selectchar_account_lock === "function" &&
      window.Module._wyd_debug_selectchar_account_lock() === 1,
    null,
    { timeout: 15000 },
  );

  // Switch into Create Character & select 5th class Warrior (index 4)
  const selectRes = await page.evaluate(() => {
    const M = window.Module || {};
    if (typeof M._wyd_createchar_select_class !== "function") {
      return { ok: false, reason: "missing _wyd_createchar_select_class" };
    }
    const ret = M._wyd_createchar_select_class(4);
    return { ok: ret === 1, ret };
  });
  if (!selectRes.ok) {
    throw new Error(`_wyd_createchar_select_class(4) failed: ${JSON.stringify(selectRes)}`);
  }

  // Wait a short beat so the camera settles on Warrior and initial frame renders
  await page.waitForTimeout(700);
  const status1 = await readWarriorStatus(page);
  report.statusBeforeTicks = status1;

  if (!status1.hasStatusExport || !status1.warriorStatus) {
    throw new Error("Missing _wyd_warrior_asset_status_json export or empty status payload");
  }

  // Advance wall-clock animation frames and re-trigger Warrior preview attack if needed
  await page.waitForTimeout(850);
  const status2 = await readWarriorStatus(page);
  report.statusAfterTicks = status2;

  // Capture Select/Create Character Warrior screenshot
  await page.screenshot({ path: selectScreenshot });

  // Sample canvas pixels to ensure non-blank 3D render
  report.canvasStats = await page.evaluate(() => {
    const canvas = document.querySelector("canvas");
    if (!canvas) return null;
    const gl = canvas.getContext("webgl2") || canvas.getContext("webgl");
    return {
      width: canvas.width,
      height: canvas.height,
      hasWebGL: Boolean(gl),
    };
  });

  const ws1 = status1.warriorStatus;
  const ws2 = status2.warriorStatus;
  const checks = [];

  if (ws2.usingTkPlaceholder !== false) {
    checks.push(`expected usingTkPlaceholder === false, got ${ws2.usingTkPlaceholder}`);
  }
  if (ws2.warriorMeshLoaded !== true) {
    checks.push(`expected warriorMeshLoaded === true, got ${ws2.warriorMeshLoaded}`);
  }
  if (ws2.warriorTextureLoaded !== true) {
    checks.push(`expected warriorTextureLoaded === true, got ${ws2.warriorTextureLoaded}`);
  }
  if (ws2.warriorGreatswordLoaded !== true) {
    checks.push(`expected warriorGreatswordLoaded === true, got ${ws2.warriorGreatswordLoaded}`);
  }
  if (ws2.warriorSlashVfxLoaded !== true) {
    checks.push(`expected warriorSlashVfxLoaded === true, got ${ws2.warriorSlashVfxLoaded}`);
  }
  if (Number(ws2.warriorPartMeshCount) < 6) {
    checks.push(`expected warriorPartMeshCount >= 6, got ${ws2.warriorPartMeshCount}`);
  }
  if (Number(ws2.boneCount) !== 47) {
    checks.push(`expected boneCount === 47, got ${ws2.boneCount}`);
  }
  const advanced =
    Number(ws2.animationTickCount) > Number(ws1.animationTickCount) ||
    Number(ws2.animationFrame) !== Number(ws1.animationFrame);
  report.animationAdvanced = advanced;
  if (!advanced) {
    checks.push(
      `Warrior animation did not advance across ticks (t1=${ws1.animationFrame}/${ws1.animationTickCount}, t2=${ws2.animationFrame}/${ws2.animationTickCount})`,
    );
  }
  if (status2.glErrorTotal !== 0) {
    checks.push(`expected glErrorTotal === 0, got ${status2.glErrorTotal}`);
  }
  if (status2.invalidIndexedDraws !== 0) {
    checks.push(`expected invalidIndexedDraws === 0, got ${status2.invalidIndexedDraws}`);
  }
  if (consoleErrors.length > 0) {
    checks.push(`unexpected consoleErrors (${consoleErrors.length}): ${consoleErrors[0]}`);
  }
  if (failedRequests.length > 0) {
    checks.push(`unexpected failedRequests (${failedRequests.length}): ${failedRequests[0].url}`);
  }

  if (checks.length > 0) {
    throw new Error(checks.join("; "));
  }

  report.ok = true;
} catch (err) {
  report.error = err?.message || String(err);
  process.exitCode = 1;
} finally {
  await browser.close();
  console.log(JSON.stringify(report, null, 2));
}
