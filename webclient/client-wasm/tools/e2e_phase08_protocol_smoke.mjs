#!/usr/bin/env node

import { execFileSync } from "node:child_process";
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
const slot = Number.parseInt(args.get("--slot") || "0", 10);
const timeoutMs = Number.parseInt(args.get("--timeout-ms") || "180000", 10);
const dbsrvContainer = args.get("--dbsrv-container") || "openwyd-dbsrv-1";
const tmsrvContainer = args.get("--tmsrv-container") || "openwyd-tmsrv-1";
const postgresContainer = args.get("--postgres-container") || "openwyd-postgres-1";
const pgUser = args.get("--pg-user") || "openwyd";
const pgDb = args.get("--pg-db") || "openwyd";
const reportPath = path.resolve(
  args.get("--report") || "webclient/client-wasm/build/reports/e2e-phase08-protocol-smoke.json",
);

const REQUIRED_EXPORTS = [
  "_wyd_send_skill_preset_sync",
  "_wyd_send_transcendence_cast",
  "_wyd_send_equip_enhance_v2",
  "_wyd_send_equip_transfer",
  "_wyd_send_season_progress_req",
  "_wyd_send_season_claim",
  "_wyd_get_season_progress_json",
  "_wyd_debug_selectchar_unlock",
  "_wyd_debug_selectchar_account_lock",
  "_wyd_debug_selectchar_enter",
];

function buildPlayUrl(baseUrl) {
  const target = new URL(baseUrl);
  if (!target.pathname.endsWith("startup_harness.html")) {
    target.pathname = target.pathname.replace(/\/?$/, "/startup_harness.html");
  }
  target.searchParams.set("mode", "play");
  target.searchParams.set("state", "7");
  target.searchParams.set("logical", "800x600");
  target.searchParams.set("fit", "actual");
  target.searchParams.set("fieldMode", "real");
  target.searchParams.set("autoboot", "1");
  target.searchParams.set("autostart", "1");
  target.searchParams.set("touch", "1");
  target.searchParams.set("host", host);
  target.searchParams.set("account", account);
  target.searchParams.set("password", password);
  return target.toString();
}

function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

function querySidecarJson(urlPath) {
  const out = execFileSync(
    "docker",
    ["exec", dbsrvContainer, "wget", "-qO-", `http://127.0.0.1:7515${urlPath}`],
    { encoding: "utf-8", timeout: 15000 },
  );
  return JSON.parse(out);
}

function queryPostgresPresets(charId) {
  const sql = `SELECT preset_index, name, is_active FROM character_skill_presets WHERE character_id = ${Number(charId)} ORDER BY preset_index ASC;`;
  const out = execFileSync(
    "docker",
    ["exec", postgresContainer, "psql", "-U", pgUser, "-d", pgDb, "-AtF", "|", "-c", sql],
    { encoding: "utf-8", timeout: 15000 },
  );
  return out
    .trim()
    .split("\n")
    .filter(Boolean)
    .map((line) => {
      const [presetIndex, name, isActive] = line.split("|");
      return {
        preset_index: Number.parseInt(presetIndex, 10),
        name,
        is_active: isActive === "t",
      };
    });
}

async function restartTmsrvAndWaitHealthy(maxWaitMs = 90000) {
  execFileSync("docker", ["restart", tmsrvContainer], { encoding: "utf-8", timeout: 30000 });
  const deadline = Date.now() + maxWaitMs;
  while (Date.now() < deadline) {
    try {
      const status = execFileSync(
        "docker",
        ["inspect", "--format", "{{.State.Health.Status}}", tmsrvContainer],
        { encoding: "utf-8", timeout: 10000 },
      ).trim();
      if (status === "healthy") {
        // Allow TMSrv a brief moment after listening port check to accept connections cleanly.
        await sleep(1000);
        return true;
      }
    } catch {
      // ignore transient inspect errors during restart
    }
    await sleep(1000);
  }
  throw new Error(`Timed out waiting for ${tmsrvContainer} to become healthy after restart`);
}

async function readRuntimeSnapshot(page) {
  return page.evaluate((requiredExports) => {
    const M = window.Module || {};
    const call = (name, ...a) => (typeof M[name] === "function" ? M[name](...a) : null);
    const str = (name) => {
      if (typeof M[name] !== "function" || typeof M.UTF8ToString !== "function") return null;
      const ptr = M[name]();
      return ptr ? M.UTF8ToString(ptr >>> 0) : "";
    };
    const missingExports = requiredExports.filter((name) => typeof M[name] !== "function");
    let seasonProgress = null;
    const rawSeason = str("_wyd_get_season_progress_json");
    if (rawSeason) {
      try {
        seasonProgress = JSON.parse(rawSeason);
      } catch {
        seasonProgress = { raw: rawSeason };
      }
    }
    return {
      gameState: call("_wyd_get_game_state"),
      sceneType: call("_wyd_get_scene_type"),
      fieldInitialized: call("_wyd_field_initialized"),
      glErrorTotal: call("_wyd_d3d9_gl_error_total"),
      missingExports,
      seasonProgress,
      socket: {
        bytesSent: call("_wyd_socket_bytes_sent"),
        bytesReceived: call("_wyd_socket_bytes_received"),
        lastSentOpcode: call("_wyd_socket_last_sent_opcode"),
        lastRecvOpcode: call("_wyd_socket_last_recv_opcode"),
      },
    };
  }, REQUIRED_EXPORTS);
}

async function loginAndEnterField(browser, targetUrl, consoleErrors) {
  const context = await browser.newContext({
    viewport: { width: 915, height: 600 },
    hasTouch: true,
  });
  await context.setExtraHTTPHeaders({ "Cache-Control": "no-cache", Pragma: "no-cache" });
  const page = await context.newPage();
  page.on("console", (msg) => {
    if (msg.type() === "error") consoleErrors.push(msg.text());
  });
  page.on("pageerror", (err) => consoleErrors.push(err?.message || String(err)));

  await page.goto(targetUrl, { waitUntil: "load", timeout: timeoutMs });
  await page.waitForFunction(() => window.__runtimeReady === true, null, { timeout: timeoutMs });

  const initialSnap = await readRuntimeSnapshot(page);
  if (initialSnap.missingExports.length > 0) {
    throw new Error(`Missing required WASM exports: ${initialSnap.missingExports.join(", ")}`);
  }

  await page.waitForFunction(
    () =>
      window.Module &&
      typeof window.Module._wyd_get_game_state === "function" &&
      window.Module._wyd_get_game_state() === 7,
    null,
    { timeout: 30000 },
  );

  const loginRet = await page.evaluate(() => window.runDummyLogin());
  if (loginRet !== 1) {
    throw new Error(`runDummyLogin returned ${loginRet}`);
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

  const unlockRet = await page.evaluate(
    (token) =>
      window.Module.ccall("wyd_debug_selectchar_unlock", "number", ["string"], [token]),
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

  const enterRet = await page.evaluate(
    (charSlot) => window.Module._wyd_debug_selectchar_enter(charSlot),
    slot,
  );
  if (enterRet !== 1) {
    throw new Error(`_wyd_debug_selectchar_enter(${slot}) returned ${enterRet}`);
  }

  await page.waitForFunction(
    () =>
      window.Module &&
      typeof window.Module._wyd_get_game_state === "function" &&
      window.Module._wyd_get_game_state() === 0 &&
      typeof window.Module._wyd_field_initialized === "function" &&
      window.Module._wyd_field_initialized() === 1,
    null,
    { timeout: 45000 },
  );

  // Wait for TMSrv ProcessSecTimer() (1 Hz) to drain sidecar session hydration.
  await sleep(2200);
  return { context, page };
}

async function requestSeasonProgressAndWait(page, minRxCount = 1) {
  const sendRet = await page.evaluate(() => window.Module._wyd_send_season_progress_req());
  if (sendRet !== 1) {
    throw new Error(`_wyd_send_season_progress_req() returned ${sendRet}`);
  }
  const deadline = Date.now() + 15000;
  let last = null;
  while (Date.now() < deadline) {
    const snap = await readRuntimeSnapshot(page);
    last = snap.seasonProgress;
    if (last && last.received === true && last.rxCount >= minRxCount && last.seasonId === 1) {
      return snap;
    }
    await sleep(150);
  }
  throw new Error(`Timed out waiting for 0x4105 SeasonProgress reply; last=${JSON.stringify(last)}`);
}

const targetUrl = buildPlayUrl(rawUrl);
const uniquePresetName = `P08_${Date.now().toString(36).slice(-8)}`;
const targetPresetIndex = 2;
const consoleErrors = [];

const report = {
  ok: false,
  url: targetUrl,
  account,
  slot,
  uniquePresetName,
  targetPresetIndex,
  phase1: null,
  sidecarBeforeRestart: null,
  postgresBeforeRestart: null,
  tmsrvRestarted: false,
  phase2: null,
  sidecarAfterRestart: null,
  postgresAfterRestart: null,
  glErrorTotal: null,
  consoleErrors,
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
  // Phase 1: Real login -> enter character -> 0x4105 -> 0x4106 -> 0x4101 save + HUD switch -> verify DB
  const session1 = await loginAndEnterField(browser, targetUrl, consoleErrors);
  try {
    const afterSeason1 = await requestSeasonProgressAndWait(session1.page, 1);

    // Exercise 0x4106 SeasonClaim round-trip as well.
    const claimSendRet = await session1.page.evaluate(() =>
      window.Module._wyd_send_season_claim(1, 1, 0),
    );
    if (claimSendRet !== 1) {
      throw new Error(`_wyd_send_season_claim returned ${claimSendRet}`);
    }
    let claimSnap = null;
    const claimDeadline = Date.now() + 10000;
    while (Date.now() < claimDeadline) {
      claimSnap = await readRuntimeSnapshot(session1.page);
      if (claimSnap.seasonProgress && claimSnap.seasonProgress.lastClaimRxCount >= 1) {
        break;
      }
      await sleep(150);
    }
    if (!claimSnap?.seasonProgress || claimSnap.seasonProgress.lastClaimRxCount < 1) {
      throw new Error(`Timed out waiting for 0x4106 SeasonClaim reply`);
    }

    // Save preset 2 with unique name (Action = 0) and then switch to preset 2 via Mobile HUD (Action = 1).
    const saveRet = await session1.page.evaluate(
      ({ idx, name }) =>
        window.Module.ccall(
          "wyd_send_skill_preset_sync",
          "number",
          ["number", "number", "number", "number", "string"],
          [0, idx, 0, 0, name],
        ),
      { idx: targetPresetIndex, name: uniquePresetName },
    );
    if (saveRet !== 1) {
      throw new Error(`wyd_send_skill_preset_sync(save) returned ${saveRet}`);
    }
    await sleep(400);

    await session1.page.waitForSelector(`[data-testid="mobile-preset-${targetPresetIndex}"]`, {
      timeout: 15000,
    });
    await session1.page
      .locator(`[data-testid="mobile-preset-${targetPresetIndex}"]`)
      .dispatchEvent("pointerdown", { pointerId: 21 });

    // Poll sidecar :7515 until PostgreSQL has our saved + active preset row.
    const dbDeadline = Date.now() + 15000;
    let resolved = null;
    let charPresets = null;
    let matchedRow = null;
    while (Date.now() < dbDeadline) {
      resolved = querySidecarJson(
        `/v1/sessions/resolve?account=${encodeURIComponent(account)}&slot=${slot}&season_id=season-1`,
      );
      if (resolved && resolved.character_id > 0) {
        charPresets = querySidecarJson(`/v1/characters/${resolved.character_id}/skill-presets`);
        matchedRow = (charPresets.presets || []).find(
          (p) =>
            p.preset_index === targetPresetIndex &&
            p.name === uniquePresetName &&
            p.is_active === true,
        );
        if (matchedRow) break;
      }
      await sleep(300);
    }
    if (!matchedRow) {
      throw new Error(
        `Persisted preset not observed on sidecar :7515; last=${JSON.stringify(charPresets)}`,
      );
    }

    const pgRows1 = queryPostgresPresets(resolved.character_id);
    const pgMatched1 = pgRows1.find(
      (r) =>
        r.preset_index === targetPresetIndex &&
        r.name === uniquePresetName &&
        r.is_active === true,
    );
    if (!pgMatched1) {
      throw new Error(`Persisted preset missing in PostgreSQL: ${JSON.stringify(pgRows1)}`);
    }

    const finalSnap1 = await readRuntimeSnapshot(session1.page);
    report.phase1 = {
      seasonProgress: afterSeason1.seasonProgress,
      seasonClaim: claimSnap.seasonProgress,
      glErrorTotal: finalSnap1.glErrorTotal,
      socket: finalSnap1.socket,
    };
    report.sidecarBeforeRestart = {
      accountId: resolved.account_id,
      characterId: resolved.character_id,
      presets: charPresets.presets,
    };
    report.postgresBeforeRestart = pgRows1;
  } finally {
    await session1.context.close();
  }

  // Phase 2: Restart TMSrv container and verify re-login + hydration + persistence survives restart.
  report.tmsrvRestarted = await restartTmsrvAndWaitHealthy();

  const session2 = await loginAndEnterField(browser, targetUrl, consoleErrors);
  try {
    const afterSeason2 = await requestSeasonProgressAndWait(session2.page, 1);

    // Send Switch-only (Action = 1, NO Save!) to preset 2.
    // If TMSrv hydrated preset 2 from PostgreSQL on re-login, SyncSkillPresetAsync keeps uniquePresetName.
    // If hydration had failed, TMSrv would overwrite it with default "Preset 3".
    const switchRet2 = await session2.page.evaluate(
      (idx) => window.Module._wyd_send_skill_preset_sync(1, idx, 0, 0, 0),
      targetPresetIndex,
    );
    if (switchRet2 !== 1) {
      throw new Error(`Post-restart _wyd_send_skill_preset_sync(switch) returned ${switchRet2}`);
    }
    await sleep(1500);

    const resolved2 = querySidecarJson(
      `/v1/sessions/resolve?account=${encodeURIComponent(account)}&slot=${slot}&season_id=season-1`,
    );
    const charPresets2 = querySidecarJson(
      `/v1/characters/${resolved2.character_id}/skill-presets`,
    );
    const matchedAfter = (charPresets2.presets || []).find(
      (p) =>
        p.preset_index === targetPresetIndex &&
        p.name === uniquePresetName &&
        p.is_active === true,
    );
    if (!matchedAfter) {
      throw new Error(
        `Preset did not survive TMSrv restart + re-login hydration! got=${JSON.stringify(charPresets2)}`,
      );
    }

    const pgRows2 = queryPostgresPresets(resolved2.character_id);
    const pgMatched2 = pgRows2.find(
      (r) =>
        r.preset_index === targetPresetIndex &&
        r.name === uniquePresetName &&
        r.is_active === true,
    );
    if (!pgMatched2) {
      throw new Error(`Preset missing in PostgreSQL after restart: ${JSON.stringify(pgRows2)}`);
    }

    const finalSnap2 = await readRuntimeSnapshot(session2.page);
    report.phase2 = {
      seasonProgress: afterSeason2.seasonProgress,
      glErrorTotal: finalSnap2.glErrorTotal,
      socket: finalSnap2.socket,
    };
    report.sidecarAfterRestart = {
      accountId: resolved2.account_id,
      characterId: resolved2.character_id,
      presets: charPresets2.presets,
    };
    report.postgresAfterRestart = pgRows2;
    if (typeof report.phase1?.glErrorTotal !== "number" || typeof finalSnap2.glErrorTotal !== "number") {
      throw new Error(
        `Missing numeric glErrorTotal telemetry (phase1=${report.phase1?.glErrorTotal}, phase2=${finalSnap2.glErrorTotal})`,
      );
    }
    report.glErrorTotal = report.phase1.glErrorTotal + finalSnap2.glErrorTotal;
  } finally {
    await session2.context.close();
  }

  report.ok =
    report.phase1?.seasonProgress?.received === true &&
    report.phase1?.seasonProgress?.seasonId === 1 &&
    report.phase1?.seasonClaim?.lastClaimRxCount >= 1 &&
    report.tmsrvRestarted === true &&
    report.phase2?.seasonProgress?.received === true &&
    report.phase2?.seasonProgress?.seasonId === 1 &&
    typeof report.phase1?.glErrorTotal === "number" &&
    typeof report.phase2?.glErrorTotal === "number" &&
    report.glErrorTotal === 0 &&
    consoleErrors.length === 0;
} catch (err) {
  report.error = err?.message || String(err);
  report.ok = false;
} finally {
  await browser.close();
}

fs.mkdirSync(path.dirname(reportPath), { recursive: true });
fs.writeFileSync(reportPath, JSON.stringify(report, null, 2) + "\n", "utf-8");
console.log(JSON.stringify(report, null, 2));
process.exit(report.ok ? 0 : 1);
