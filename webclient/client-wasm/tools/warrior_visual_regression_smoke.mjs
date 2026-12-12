#!/usr/bin/env node
/**
 * Phase 10 Task 4 visual regression smoke for the 5th class Warrior original 3D assets.
 *
 * Verifies in real Chromium + WebGL2:
 *  1. Optimized display mode: Select/Create Character Warrior preview
 *     - usingTkPlaceholder === false, all 6 Warrior meshes + textures + greatsword + slash VFX loaded
 *     - single greatsword in left hand (rightHandMesh === 0, leftHandMesh === 2995)
 *     - animation frames advance, glErrorTotal === 0, consoleErrors === []
 *     - captures /tmp/opencode/phase10_task4_warrior_select.png
 *  2. Live Armia Field scene with a freshly created Warrior character (0x20F)
 *     - creates a Warrior on a fresh demo account, enters Field
 *     - exercises idle -> move/run -> attack/transcendence VFX (TriggerWarriorTranscendenceVfx)
 *     - asserts usingTkPlaceholder === false, warriorMeshLoaded === true, warriorSwingActive === true,
 *       rightHandMesh === 0, leftHandMesh === 2995, glErrorTotal === 0, consoleErrors === []
 *     - captures /tmp/opencode/phase10_task4_warrior_field.png
 *  3. Legacy 800x600 display mode (displayMode=legacy):
 *     - verifies Warrior Create Character preview renders with optimizedViewEnabled === 0,
 *       usingTkPlaceholder === false, warriorMeshLoaded === true, glErrorTotal === 0, consoleErrors === []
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
const runSuffix = String(Date.now() % 100000).padStart(5, "0");
const demoAccount = args.get("--account") || `DEMOWR${runSuffix}`;
const demoPassword = args.get("--password") || "demo1234";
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

function buildTargetUrl(baseUrl, { account, password, displayMode = "optimized" }) {
  const target = new URL(baseUrl);
  if (!target.pathname.endsWith("startup_harness.html")) {
    target.pathname = target.pathname.replace(/\/?$/, "/startup_harness.html");
  }
  target.searchParams.set("mode", "play");
  target.searchParams.set("assetMode", assetMode);
  target.searchParams.set("displayMode", displayMode);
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
      optimizedViewEnabled: call("_wyd_optimized_view_enabled"),
      gameState: call("_wyd_get_game_state"),
      sceneType: call("_wyd_get_scene_type"),
      selCharCount: call("_wyd_selchar_char_count"),
      createClassCount: call("_wyd_createchar_class_count"),
      sample4Present: call("_wyd_selchar_sample_present", 4),
      sample4SkinPresent: call("_wyd_selchar_sample_skin_present", 4),
      sample4MeshGenerated: call("_wyd_selchar_sample_mesh_generated", 4),
      sample4FrameMeshes: call("_wyd_selchar_sample_frame_meshes", 4),
      fieldInitialized: call("_wyd_field_initialized"),
      fieldHasMyHuman: call("_wyd_field_has_my_human"),
      myHumanX: call("_wyd_field_myhuman_x"),
      myHumanY: call("_wyd_field_myhuman_y"),
      myHumanMotion: call("_wyd_field_myhuman_motion"),
      glErrorTotal: call("_wyd_d3d9_gl_error_total"),
      drawCalls: call("_wyd_d3d9_draw_calls"),
      texturedDraws: call("_wyd_d3d9_textured_draws"),
      texDecodeFail: call("_wyd_d3d9_tex_decode_fail"),
      invalidIndexedDraws: call("_wyd_d3d9_invalid_indexed_draws"),
    };
  });
}

function assertWarriorContract(label, snap, checks) {
  const ws = snap?.warriorStatus;
  if (!snap?.hasStatusExport || !ws) {
    checks.push(`${label}: missing _wyd_warrior_asset_status_json`);
    return;
  }
  if (ws.usingTkPlaceholder !== false) {
    checks.push(`${label}: expected usingTkPlaceholder===false, got ${ws.usingTkPlaceholder}`);
  }
  if (ws.warriorMeshLoaded !== true) {
    checks.push(`${label}: expected warriorMeshLoaded===true, got ${ws.warriorMeshLoaded}`);
  }
  if (ws.warriorTextureLoaded !== true) {
    checks.push(`${label}: expected warriorTextureLoaded===true, got ${ws.warriorTextureLoaded}`);
  }
  if (ws.warriorGreatswordLoaded !== true) {
    checks.push(`${label}: expected warriorGreatswordLoaded===true, got ${ws.warriorGreatswordLoaded}`);
  }
  if (ws.warriorSlashVfxLoaded !== true) {
    checks.push(`${label}: expected warriorSlashVfxLoaded===true, got ${ws.warriorSlashVfxLoaded}`);
  }
  if (Number(ws.warriorPartMeshCount) < 6) {
    checks.push(`${label}: expected warriorPartMeshCount>=6, got ${ws.warriorPartMeshCount}`);
  }
  if (Number(ws.rightHandMesh) !== 0) {
    checks.push(`${label}: expected rightHandMesh===0 (no duplicate sword), got ${ws.rightHandMesh}`);
  }
  if (Number(ws.leftHandMesh) !== 2995) {
    checks.push(`${label}: expected leftHandMesh===2995, got ${ws.leftHandMesh}`);
  }
  if (Number(ws.boneCount) !== 47) {
    checks.push(`${label}: expected boneCount===47, got ${ws.boneCount}`);
  }
  if (Number(ws.warriorSwordLength) <= 0.5) {
    checks.push(`${label}: expected warriorSwordLength>0.5, got ${ws.warriorSwordLength}`);
  }
  if (snap.glErrorTotal !== 0) {
    checks.push(`${label}: expected glErrorTotal===0, got ${snap.glErrorTotal}`);
  }
  if (snap.invalidIndexedDraws !== 0) {
    checks.push(`${label}: expected invalidIndexedDraws===0, got ${snap.invalidIndexedDraws}`);
  }
}

const optimizedUrl = buildTargetUrl(rawUrl, {
  account: demoAccount,
  password: demoPassword,
  displayMode: "optimized",
});
const consoleErrors = [];
const failedRequests = [];

const report = {
  ok: false,
  url: optimizedUrl,
  demoAccount,
  selectScreenshot,
  fieldScreenshot,
  selectBeforeTicks: null,
  selectAfterTicks: null,
  selectAnimationAdvanced: false,
  fieldIdle: null,
  fieldAfterMove: null,
  fieldAfterSkillVfx: null,
  fieldAnimationAdvanced: false,
  legacySelect: null,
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

  const attachErrorListeners = (p, tag) => {
    p.on("console", (msg) => {
      if (msg.type() === "error") consoleErrors.push(`[${tag}] ${msg.text()}`);
    });
    p.on("pageerror", (err) => consoleErrors.push(`[${tag}] ${err?.message || String(err)}`));
    p.on("requestfailed", (req) => {
      const reqUrl = req.url();
      const failureText = req.failure()?.errorText || "unknown";
      if (failureText === "net::ERR_ABORTED" && /\/music\/[^/]+\.mp3(?:\?|$)/i.test(reqUrl)) {
        return;
      }
      failedRequests.push({ tag, url: reqUrl, failure: failureText });
    });
  };
  attachErrorListeners(page, "optimized");

  // -------------------------------------------------------------------------
  // 1. Optimized mode: Select/Create Character Warrior preview
  // -------------------------------------------------------------------------
  await page.goto(optimizedUrl, { waitUntil: "domcontentloaded", timeout: timeoutMs });
  await page.waitForFunction(
    () =>
      window.__runtimeReady === true &&
      window.Module &&
      typeof window.Module._wyd_get_game_state === "function" &&
      window.Module._wyd_get_game_state() === 7,
    null,
    { timeout: timeoutMs },
  );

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

  // Unlock SelectCharacter numeric lock (DEMO* accounts may auto-unlock on login)
  await page.evaluate(
    (token) => {
      const M = window.Module || {};
      if (typeof M._wyd_debug_selectchar_account_lock === "function" &&
          M._wyd_debug_selectchar_account_lock() === 1) {
        return;
      }
      if (typeof M.ccall === "function") {
        M.ccall("wyd_debug_selectchar_unlock", "number", ["string"], [token]);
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

  // Select 5th class Warrior (index 4)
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

  // Wait for camera pan (400ms) + initial attack animation frames
  await page.waitForTimeout(750);
  const sel1 = await readWarriorStatus(page);
  report.selectBeforeTicks = sel1;

  await page.waitForTimeout(850);
  const sel2 = await readWarriorStatus(page);
  report.selectAfterTicks = sel2;
  await page.screenshot({ path: selectScreenshot });

  // -------------------------------------------------------------------------
  // 2. Create real 5th-class Warrior (0x20F) & enter Armia Field
  // -------------------------------------------------------------------------
  const charName = `War${runSuffix}`;
  const createRet = await page.evaluate(
    (name) => {
      const M = window.Module || {};
      if (typeof M.ccall !== "function") return 0;
      return M.ccall("wyd_debug_createchar_submit", "number", ["string"], [name]);
    },
    charName,
  );
  if (createRet !== 1) {
    throw new Error(`wyd_debug_createchar_submit(${charName}) returned ${createRet}`);
  }

  // Wait for server MSG_CNFNewCharacter to populate slot 0
  await page.waitForFunction(
    () =>
      window.Module &&
      typeof window.Module._wyd_selchar_char_count === "function" &&
      window.Module._wyd_selchar_char_count() >= 1,
    null,
    { timeout: 30000 },
  );

  // Enter Armia Field with our newly created Warrior in slot 0
  const enterRet = await page.evaluate(() => window.Module._wyd_debug_selectchar_enter(0));
  if (enterRet !== 1) {
    throw new Error(`_wyd_debug_selectchar_enter(0) returned ${enterRet}`);
  }

  await page.waitForFunction(
    () =>
      window.__openwydTieredState?.tier1Ready === true &&
      window.Module &&
      typeof window.Module._wyd_get_game_state === "function" &&
      window.Module._wyd_get_game_state() === 0 &&
      typeof window.Module._wyd_field_initialized === "function" &&
      window.Module._wyd_field_initialized() === 1 &&
      typeof window.Module._wyd_field_has_my_human === "function" &&
      window.Module._wyd_field_has_my_human() === 1,
    null,
    { timeout: 90000 },
  );

  await page.waitForTimeout(1500);
  const field1 = await readWarriorStatus(page);
  report.fieldIdle = field1;

  // Exercise run/movement in Armia Field by clicking nearby ground
  await page.mouse.click(520, 360);
  await page.waitForTimeout(900);
  const field2 = await readWarriorStatus(page);
  report.fieldAfterMove = field2;

  // Trigger Warrior transcendence/cleave skill animation + crimson-gold slash VFX
  const vfxRet = await page.evaluate(() => {
    const M = window.Module || {};
    return typeof M._wyd_warrior_trigger_skill_vfx === "function"
      ? M._wyd_warrior_trigger_skill_vfx()
      : 0;
  });
  if (vfxRet !== 1) {
    throw new Error(`_wyd_warrior_trigger_skill_vfx() returned ${vfxRet}`);
  }
  await page.waitForTimeout(350);
  const field3 = await readWarriorStatus(page);
  report.fieldAfterSkillVfx = field3;
  await page.screenshot({ path: fieldScreenshot });

  // -------------------------------------------------------------------------
  // 3. Legacy 800x600 display mode verification (displayMode=legacy)
  // -------------------------------------------------------------------------
  const legacyPage = await context.newPage();
  attachErrorListeners(legacyPage, "legacy");
  const legacyUrl = buildTargetUrl(rawUrl, {
    account: demoAccount,
    password: demoPassword,
    displayMode: "legacy",
  });
  // Close optimized page first so the demo account session disconnects cleanly before legacy login
  await page.close();
  await legacyPage.waitForTimeout(600);

  await legacyPage.goto(legacyUrl, { waitUntil: "domcontentloaded", timeout: timeoutMs });
  await legacyPage.waitForFunction(
    () =>
      window.__runtimeReady === true &&
      window.Module &&
      typeof window.Module._wyd_get_game_state === "function" &&
      window.Module._wyd_get_game_state() === 7,
    null,
    { timeout: timeoutMs },
  );
  const legLoginRet = await legacyPage.evaluate(() => window.runDummyLogin());
  if (legLoginRet !== 1) {
    throw new Error(`legacy runDummyLogin() returned ${legLoginRet}`);
  }
  await legacyPage.waitForFunction(
    () =>
      window.Module &&
      typeof window.Module._wyd_get_game_state === "function" &&
      window.Module._wyd_get_game_state() === 5,
    null,
    { timeout: 30000 },
  );
  await legacyPage.evaluate(() => window.Module._wyd_createchar_select_class(4));
  await legacyPage.waitForTimeout(700);
  const legacySnap = await readWarriorStatus(legacyPage);
  report.legacySelect = legacySnap;

  // -------------------------------------------------------------------------
  // Assertions
  // -------------------------------------------------------------------------
  const checks = [];
  assertWarriorContract("selectchar(optimized)", sel2, checks);
  assertWarriorContract("field(optimized)", field3, checks);
  assertWarriorContract("selectchar(legacy)", legacySnap, checks);

  const selAdvanced =
    Number(sel2?.warriorStatus?.animationTickCount) >
      Number(sel1?.warriorStatus?.animationTickCount) ||
    Number(sel2?.warriorStatus?.animationFrame) !==
      Number(sel1?.warriorStatus?.animationFrame);
  report.selectAnimationAdvanced = selAdvanced;
  if (!selAdvanced) {
    checks.push("selectchar: Warrior animation did not advance across ticks");
  }

  const fieldAdvanced =
    Number(field3?.warriorStatus?.animationTickCount) >
      Number(field1?.warriorStatus?.animationTickCount) ||
    Number(field3?.warriorStatus?.animationFrame) !==
      Number(field1?.warriorStatus?.animationFrame);
  report.fieldAnimationAdvanced = fieldAdvanced;
  if (!fieldAdvanced) {
    checks.push("field: Warrior animation did not advance across ticks");
  }
  if (field3?.sceneType !== 30000) {
    checks.push(`field: expected sceneType===30000 (ESCENE_FIELD), got ${field3?.sceneType}`);
  }
  if (Number(field3?.warriorStatus?.warriorVfxTriggerCount) < 1) {
    checks.push(
      `field: expected warriorVfxTriggerCount>=1, got ${field3?.warriorStatus?.warriorVfxTriggerCount}`,
    );
  }
  if (field3?.warriorStatus?.warriorSwingActive !== true) {
    checks.push(
      `field: expected warriorSwingActive===true, got ${field3?.warriorStatus?.warriorSwingActive}`,
    );
  }
  if (legacySnap?.optimizedViewEnabled !== 0) {
    checks.push(
      `legacy: expected optimizedViewEnabled===0, got ${legacySnap?.optimizedViewEnabled}`,
    );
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
