import fs from "node:fs";
import path from "node:path";
import { createRequire } from "node:module";

const require = createRequire(import.meta.url);
let chromium;
try {
  ({ chromium } = require("playwright"));
} catch {
  ({ chromium } = require("playwright-core"));
}

const args = process.argv.slice(2);
function getArg(flag, fallback) {
  const idx = args.indexOf(flag);
  return idx >= 0 && args[idx + 1] ? args[idx + 1] : fallback;
}

const BASE_URL = getArg("--url", "http://10.24.96.74:9090/");
const OUT_DIR = getArg("--out", "/tmp/opencode/wydm_mobile_e2e");
const EXEC_PATH = process.env.PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH || "/usr/bin/google-chrome";

fs.mkdirSync(OUT_DIR, { recursive: true });

async function launchBrowser() {
  return chromium.launch({
    headless: true,
    executablePath: fs.existsSync(EXEC_PATH) ? EXEC_PATH : undefined,
    args: [
      "--no-sandbox",
      "--disable-setuid-sandbox",
      "--use-gl=angle",
      "--use-angle=swiftshader",
      "--enable-unsafe-swiftshader",
      "--ignore-gpu-blocklist",
    ],
  });
}

async function readBridgeState(page) {
  return page.evaluate(() => {
    const M = window.Module;
    if (!M || typeof M._wyd_bridge_get_state_json !== "function" || typeof M.UTF8ToString !== "function") {
      return null;
    }
    try {
      const ptr = M._wyd_bridge_get_state_json();
      return ptr ? JSON.parse(M.UTF8ToString(ptr >>> 0)) : null;
    } catch {
      return null;
    }
  });
}

async function readBridgeQuests(page) {
  return page.evaluate(() => {
    const M = window.Module;
    if (!M || typeof M._wyd_bridge_get_quests_json !== "function" || typeof M.UTF8ToString !== "function") {
      return null;
    }
    try {
      const ptr = M._wyd_bridge_get_quests_json();
      return ptr ? JSON.parse(M.UTF8ToString(ptr >>> 0)) : null;
    } catch {
      return null;
    }
  });
}

async function readGlErrors(page) {
  return page.evaluate(() => {
    if (typeof window.__wydGlErrorTotal === "number") return window.__wydGlErrorTotal;
    const M = window.Module;
    if (M && typeof M._wyd_d3d9_gl_error_total === "function") return Number(M._wyd_d3d9_gl_error_total() || 0);
    if (M && typeof M._wyd_get_gl_error_count === "function") return Number(M._wyd_get_gl_error_count() || 0);
    return 0;
  });
}

async function waitForWasmReady(page) {
  await page.waitForFunction(
    () => typeof window.Module === "object" && typeof window.Module._wyd_bridge_get_state_json === "function",
    null,
    { timeout: 180000 }
  );
}

async function runPrimaryFlow(browser) {
  const context = await browser.newContext({ viewport: { width: 1280, height: 720 } });
  const page = await context.newPage();
  const consoleErrors = [];
  page.on("console", (msg) => {
    if (msg.type() === "error") consoleErrors.push(msg.text());
  });
  page.on("pageerror", (err) => consoleErrors.push(String(err)));

  const summary = {
    viewport: "1280x720",
    mobileRootMounted: false,
    chromeMode: null,
    loginEnteredSelChar: false,
    warriorCreated: false,
    enteredField: false,
    lv0MaxHp: null,
    lv0MaxMp: null,
    movedDelta: 0,
    questActive: null,
    drawerOpened: false,
    glErrorTotal: 0,
    consoleErrors,
  };

  try {
    const loginUrl = BASE_URL.includes("?") ? `${BASE_URL}&demo=0` : `${BASE_URL}?demo=0`;
    await page.goto(loginUrl, { waitUntil: "domcontentloaded", timeout: 60000 });
    await waitForWasmReady(page);
    await page.waitForSelector("#wydm-mobile-root", { timeout: 30000 });
    await page.waitForFunction(
      () => {
        const M = window.Module;
        if (!M || !M._wyd_bridge_get_state_json) return false;
        try {
          const s = JSON.parse(M.UTF8ToString(M._wyd_bridge_get_state_json() >>> 0));
          return s && s.scene && s.scene !== "none";
        } catch {
          return false;
        }
      },
      null,
      { timeout: 120000 }
    );
    summary.mobileRootMounted = true;

    await page.waitForTimeout(1000);
    await page.screenshot({ path: path.join(OUT_DIR, "01_login_1280x720.png") });

    const bootState = await readBridgeState(page);
    summary.chromeMode = bootState?.chromeMode ?? null;

    // Register a unique test account via gateway HTTP API so login is deterministic
    const suffix = String(Date.now()).slice(-6);
    const account = `mob${suffix}`;
    const password = `Pass!${suffix}`;
    const regRes = await page.evaluate(
      async ({ acc, pwd }) => {
        const res = await fetch("/api/auth/register", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ username: acc, password: pwd }),
        });
        return { status: res.status, text: await res.text().catch(() => "") };
      },
      { acc: account, pwd: password }
    );
    if (regRes.status !== 201 && regRes.status !== 409) {
      throw new Error(`Register failed: ${JSON.stringify(regRes)}`);
    }

    // Fill mobile login form & submit
    await page.fill('[data-field="login-account"]', account);
    await page.fill('[data-field="login-password"]', password);
    await page.click('[data-action="submit-login"]');

    await page.waitForFunction(
      () => {
        const M = window.Module;
        if (!M || !M._wyd_bridge_get_state_json) return false;
        try {
          const s = JSON.parse(M.UTF8ToString(M._wyd_bridge_get_state_json() >>> 0));
          return s.scene === "selectChar" || s.scene === "selectchar" || s.scene === "createchar";
        } catch {
          return false;
        }
      },
      null,
      { timeout: 30000 }
    );
    summary.loginEnteredSelChar = true;
    await page.waitForTimeout(1200);
    await page.screenshot({ path: path.join(OUT_DIR, "02_selchar_1280x720.png") });

    // Create Warrior (classId=4)
    await page.click('[data-action="open-create-char"]');
    await page.click('[data-class-id="4"]');
    const charName = `战神${suffix.slice(-4)}`;
    await page.fill('[data-field="create-char-name"]', charName);
    await page.click('[data-action="submit-create-char"]');

    await page.waitForFunction(
      () => {
        const M = window.Module;
        try {
          const s = JSON.parse(M.UTF8ToString(M._wyd_bridge_get_state_json() >>> 0));
          return Array.isArray(s.charSlots) && s.charSlots.some((c) => c && c.name);
        } catch {
          return false;
        }
      },
      null,
      { timeout: 20000 }
    );
    summary.warriorCreated = true;
    await page.waitForTimeout(800);
    await page.screenshot({ path: path.join(OUT_DIR, "03_selchar_warrior_1280x720.png") });

    // Enter world
    await page.click('[data-action="enter-world"]');
    await page.waitForFunction(
      () => {
        const M = window.Module;
        try {
          const s = JSON.parse(M.UTF8ToString(M._wyd_bridge_get_state_json() >>> 0));
          return s.scene === "field" && s.player && s.player.x > 0;
        } catch {
          return false;
        }
      },
      null,
      { timeout: 30000 }
    );
    summary.enteredField = true;
    await page.waitForTimeout(2000);
    await page.screenshot({ path: path.join(OUT_DIR, "04_field_armia_1280x720.png") });

    const fieldBefore = await readBridgeState(page);
    summary.lv0MaxHp = fieldBefore?.player?.maxHp ?? null;
    summary.lv0MaxMp = fieldBefore?.player?.maxMp ?? null;
    const startX = fieldBefore?.player?.x || 0;
    const startY = fieldBefore?.player?.y || 0;

    // Move with WASD (KeyD) for 1.2s
    await page.keyboard.down("KeyD");
    await page.waitForTimeout(1200);
    await page.keyboard.up("KeyD");
    await page.waitForTimeout(800);

    const fieldAfter = await readBridgeState(page);
    const endX = fieldAfter?.player?.x || 0;
    const endY = fieldAfter?.player?.y || 0;
    summary.movedDelta = Math.hypot(endX - startX, endY - startY);

    // Check quest tracker and click once
    summary.questActive = await readBridgeQuests(page);
    const questCard = await page.$('[data-action="quest-tracker"]');
    if (questCard) {
      await questCard.click();
      await page.waitForTimeout(800);
    }

    // Open Skills drawer and screenshot
    await page.click('[data-action="open-drawer-skills"]');
    await page.waitForTimeout(400);
    summary.drawerOpened = await page.evaluate(() => {
      const el = document.querySelector('[data-drawer-content="skills"]');
      return Boolean(el && !el.hidden);
    });
    await page.screenshot({ path: path.join(OUT_DIR, "05_skills_drawer_1280x720.png") });
    await page.click('[data-action="close-drawer"]');

    summary.glErrorTotal = await readGlErrors(page);
  } finally {
    await context.close();
  }
  return summary;
}

async function runViewportCheck(browser, { name, width, height, url, screenshotName }) {
  const context = await browser.newContext({ viewport: { width, height } });
  const page = await context.newPage();
  const consoleErrors = [];
  page.on("console", (msg) => {
    if (msg.type() === "error") consoleErrors.push(msg.text());
  });
  page.on("pageerror", (err) => consoleErrors.push(String(err)));

  let mobileRootPresent = false;
  let chromeMode = null;
  let glErrorTotal = 0;
  try {
    await page.goto(url, { waitUntil: "domcontentloaded", timeout: 60000 });
    await waitForWasmReady(page);
    await page.waitForFunction(
      () => {
        const M = window.Module;
        if (!M || !M._wyd_bridge_get_state_json) return false;
        try {
          const s = JSON.parse(M.UTF8ToString(M._wyd_bridge_get_state_json() >>> 0));
          return s && s.scene && s.scene !== "none";
        } catch {
          return false;
        }
      },
      null,
      { timeout: 120000 }
    );
    await page.waitForTimeout(1200);
    mobileRootPresent = await page.evaluate(() => Boolean(document.getElementById("wydm-mobile-root")));
    const st = await readBridgeState(page);
    chromeMode = st?.chromeMode ?? null;
    glErrorTotal = await readGlErrors(page);
    await page.screenshot({ path: path.join(OUT_DIR, screenshotName) });
  } finally {
    await context.close();
  }
  return { name, width, height, url, mobileRootPresent, chromeMode, glErrorTotal, consoleErrors };
}

async function main() {
  const browser = await launchBrowser();
  const report = { url: BASE_URL, outDir: OUT_DIR, primary: null, checks: [] };
  try {
    report.primary = await runPrimaryFlow(browser);
    const classicUrl = BASE_URL.includes("?") ? `${BASE_URL}&ui=classic` : `${BASE_URL}?ui=classic`;
    const mobile800Url = BASE_URL.includes("?") ? `${BASE_URL}&demo=0` : `${BASE_URL}?demo=0`;
    report.checks.push(
      await runViewportCheck(browser, {
        name: "800x600_mobile",
        width: 800,
        height: 600,
        url: mobile800Url,
        screenshotName: "06_viewport_800x600.png",
      })
    );
    report.checks.push(
      await runViewportCheck(browser, {
        name: "915x412_mobile",
        width: 915,
        height: 412,
        url: mobile800Url,
        screenshotName: "07_viewport_915x412.png",
      })
    );
    report.checks.push(
      await runViewportCheck(browser, {
        name: "1280x720_classic_fallback",
        width: 1280,
        height: 720,
        url: classicUrl,
        screenshotName: "08_classic_fallback_1280x720.png",
      })
    );
  } finally {
    await browser.close();
  }

  console.log(JSON.stringify(report, null, 2));

  const allConsoleErrors = [
    ...(report.primary?.consoleErrors || []),
    ...report.checks.flatMap((c) => c.consoleErrors || []),
  ];
  const totalGlErrors =
    (report.primary?.glErrorTotal || 0) +
    report.checks.reduce((acc, c) => acc + (c.glErrorTotal || 0), 0);

  const ok =
    report.primary?.mobileRootMounted &&
    report.primary?.enteredField &&
    report.primary?.lv0MaxHp !== null &&
    report.primary.lv0MaxHp < 200 &&
    report.primary.drawerOpened &&
    report.checks.find((c) => c.name === "1280x720_classic_fallback")?.mobileRootPresent === false &&
    totalGlErrors === 0 &&
    allConsoleErrors.length === 0;

  if (!ok) {
    process.exitCode = 1;
  }
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
