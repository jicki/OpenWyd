#!/usr/bin/env node

import { execFileSync } from "node:child_process";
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
const rawUrl = args.get("--url") || "http://127.0.0.1:9090/";
const pgContainer = args.get("--pg-container") || "openwyd-wydm-9090-postgres-1";
const pgUser = args.get("--pg-user") || "openwyd";
const pgDb = args.get("--pg-db") || "openwyd";
const timeoutMs = Number.parseInt(args.get("--timeout-ms") || "120000", 10);

function buildEntryUrl(baseUrl) {
  const target = new URL(baseUrl);
  target.searchParams.set("assetMode", "tiered");
  target.searchParams.set("locale", "zh");
  return target.toString();
}

function cleanupSyntheticAccount(username) {
  if (!/^[A-Za-z0-9_]{4,12}$/.test(username)) {
    return { attempted: false, ok: false, error: "invalid username pattern" };
  }
  try {
    const out = execFileSync(
      "docker",
      [
        "exec",
        pgContainer,
        "psql",
        "-U",
        pgUser,
        "-d",
        pgDb,
        "-t",
        "-A",
        "-c",
        `DELETE FROM accounts WHERE lower(username) = lower('${username}');`,
      ],
      { encoding: "utf8", stdio: ["ignore", "pipe", "pipe"] },
    ).trim();
    return { attempted: true, ok: true, output: out };
  } catch (err) {
    return {
      attempted: true,
      ok: false,
      error: err?.stderr?.toString?.() || err?.message || String(err),
    };
  }
}

const targetUrl = buildEntryUrl(rawUrl);
const suffix = `${Date.now().toString(36).slice(-5)}${Math.floor(Math.random() * 1296)
  .toString(36)
  .padStart(2, "0")}`.toUpperCase();
const username = `TY_${suffix}`.slice(0, 12);
const initialPassword = "InitPass9";
const updatedPassword = "NextPass7";
const initialPin = "123456";
const updatedPin = "654321";

const consoleErrors = [];
const pageErrors = [];
const report = {
  ok: false,
  url: targetUrl,
  finalUrl: null,
  username,
  localization: null,
  selectCharState: null,
  focusCheckRegister: null,
  registerTypedValues: null,
  registerResponse: null,
  registerFeedback: null,
  focusCheckChange: null,
  changeTypedValues: null,
  changeResponse: null,
  changeFeedback: null,
  glErrorTotal: null,
  consoleErrors,
  pageErrors,
  cleanup: null,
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

let accountCreated = false;

try {
  const context = await browser.newContext({
    viewport: { width: 1280, height: 720 },
  });
  const page = await context.newPage();

  page.on("console", (msg) => {
    if (msg.type() === "error") consoleErrors.push(msg.text());
  });
  page.on("pageerror", (err) => {
    pageErrors.push(err?.message || String(err));
  });

  // 1. Open entry URL (?assetMode=tiered&locale=zh -> redirects to startup_harness.html with demo=1).
  await page.goto(targetUrl, { waitUntil: "domcontentloaded", timeout: timeoutMs });

  // Wait until demo login reaches SelectChar (state 5) and demoSelectionUnlocked is active.
  await page.waitForFunction(
    () =>
      window.__runtimeReady === true &&
      window.__openwydDemoSelectionUnlocked === true &&
      !document.body.classList.contains("loading") &&
      window.Module &&
      typeof window.Module._wyd_get_game_state === "function" &&
      window.Module._wyd_get_game_state() === 5,
    null,
    { timeout: timeoutMs },
  );

  report.finalUrl = page.url();

  // Confirm RAF loop is actively ticking while on SelectChar.
  const selectCharFrames = await page.evaluate(
    () =>
      new Promise((resolve) => {
        let frames = 0;
        const start = performance.now();
        const step = () => {
          frames += 1;
          if (frames >= 2 && performance.now() - start >= 200) resolve(frames);
          else requestAnimationFrame(step);
        };
        requestAnimationFrame(step);
      }),
  );

  report.localization = await page.evaluate(() => ({
    title: document.title,
    displaySummary: document.querySelector("#display-controls summary")?.textContent?.trim() || "",
    dockAccountLabel: document.querySelector('[data-testid="wydm-dock-account"]')?.textContent?.trim() || "",
    locale: window.openwydPanels?.getLocale?.() || null,
  }));

  report.selectCharState = await page.evaluate(() => ({
    gameState: window.Module?._wyd_get_game_state?.() ?? null,
    demoSelectionUnlocked: window.__openwydDemoSelectionUnlocked === true,
    rafFramesObserved: 0,
  }));
  report.selectCharState.rafFramesObserved = selectCharFrames;

  // 2. Open Account modal from the dock.
  await page.locator('[data-testid="wydm-dock-account"]').click();
  await page.locator('[data-testid="auth-reg-username"]').waitFor({ state: "visible", timeout: 10000 });

  // 3. Click username input, wait >= 500ms & >= 3 animation frames, verify focus stays on input (NOT CANVAS!).
  const regUserInput = page.locator('[data-testid="auth-reg-username"]');
  await regUserInput.click();
  const focusHoldFrames = await page.evaluate(
    () =>
      new Promise((resolve) => {
        let frames = 0;
        const start = performance.now();
        const step = () => {
          frames += 1;
          if (frames >= 3 && performance.now() - start >= 500) {
            resolve({ frames, elapsedMs: Math.round(performance.now() - start) });
          } else {
            requestAnimationFrame(step);
          }
        };
        requestAnimationFrame(step);
      }),
  );
  report.focusCheckRegister = await page.evaluate((hold) => {
    const el = document.activeElement;
    return {
      tagName: el?.tagName || null,
      testId: el?.getAttribute?.("data-testid") || null,
      bodyHasPanelOpen: document.body.classList.contains("wydm-panel-open"),
      framesHeld: hold.frames,
      elapsedMs: hold.elapsedMs,
    };
  }, focusHoldFrames);
  if (report.focusCheckRegister.testId !== "auth-reg-username") {
    throw new Error(
      `Focus stolen after 500ms! activeElement=${report.focusCheckRegister.tagName} (${report.focusCheckRegister.testId})`,
    );
  }

  // 4. Type all registration fields key-by-key with real keyboard events.
  await page.keyboard.type(username, { delay: 30 });

  await page.locator('[data-testid="auth-reg-password"]').click();
  await page.keyboard.type(initialPassword, { delay: 30 });

  await page.locator('[data-testid="auth-reg-confirm"]').click();
  await page.keyboard.type(initialPassword, { delay: 30 });

  await page.locator('[data-testid="auth-reg-numeric"]').click();
  await page.keyboard.type(initialPin, { delay: 30 });

  report.registerTypedValues = await page.evaluate(() => ({
    username: document.querySelector('[data-testid="auth-reg-username"]')?.value || "",
    password: document.querySelector('[data-testid="auth-reg-password"]')?.value || "",
    confirm: document.querySelector('[data-testid="auth-reg-confirm"]')?.value || "",
    numeric: document.querySelector('[data-testid="auth-reg-numeric"]')?.value || "",
    activeTestId: document.activeElement?.getAttribute?.("data-testid") || null,
  }));

  if (
    report.registerTypedValues.username !== username ||
    report.registerTypedValues.password !== initialPassword ||
    report.registerTypedValues.confirm !== initialPassword ||
    report.registerTypedValues.numeric !== initialPin
  ) {
    throw new Error(`Typed register values mismatch: ${JSON.stringify(report.registerTypedValues)}`);
  }

  // 5. Submit registration and assert 201 Created + Chinese success message.
  const [regRes] = await Promise.all([
    page.waitForResponse(
      (res) => res.url().includes("/api/auth/register") && res.request().method() === "POST",
      { timeout: 15000 },
    ),
    page.locator('[data-testid="auth-reg-submit"]').click(),
  ]);
  const regJson = await regRes.json().catch(() => null);
  report.registerResponse = { status: regRes.status(), body: regJson };
  if (regRes.status() === 201) {
    accountCreated = true;
  }

  await page.waitForFunction(
    () => {
      const el = document.querySelector('[data-testid="auth-feedback"]');
      return Boolean(el && el.textContent && el.textContent.trim().length > 0);
    },
    null,
    { timeout: 10000 },
  );
  report.registerFeedback = await page.evaluate(() => {
    const el = document.querySelector('[data-testid="auth-feedback"]');
    return {
      text: el?.textContent?.trim() || "",
      className: el?.className || "",
    };
  });

  // 6. Switch to Change Password tab and type key-by-key.
  await page.locator('[data-testid="auth-subtab-change"]').click();
  await page.locator('[data-testid="auth-chg-username"]').waitFor({ state: "visible", timeout: 10000 });

  await page.locator('[data-testid="auth-chg-username"]').click();
  await page.waitForTimeout(500);
  report.focusCheckChange = await page.evaluate(() => {
    const el = document.activeElement;
    return {
      tagName: el?.tagName || null,
      testId: el?.getAttribute?.("data-testid") || null,
    };
  });
  if (report.focusCheckChange.testId !== "auth-chg-username") {
    throw new Error(
      `Focus stolen on change-password tab! activeElement=${report.focusCheckChange.tagName} (${report.focusCheckChange.testId})`,
    );
  }

  await page.keyboard.type(username, { delay: 30 });

  await page.locator('[data-testid="auth-chg-old-password"]').click();
  await page.keyboard.type(initialPassword, { delay: 30 });

  await page.locator('[data-testid="auth-chg-new-password"]').click();
  await page.keyboard.type(updatedPassword, { delay: 30 });

  await page.locator('[data-testid="auth-chg-numeric"]').click();
  await page.keyboard.type(updatedPin, { delay: 30 });

  report.changeTypedValues = await page.evaluate(() => ({
    username: document.querySelector('[data-testid="auth-chg-username"]')?.value || "",
    oldPassword: document.querySelector('[data-testid="auth-chg-old-password"]')?.value || "",
    newPassword: document.querySelector('[data-testid="auth-chg-new-password"]')?.value || "",
    numeric: document.querySelector('[data-testid="auth-chg-numeric"]')?.value || "",
    activeTestId: document.activeElement?.getAttribute?.("data-testid") || null,
  }));

  if (
    report.changeTypedValues.username !== username ||
    report.changeTypedValues.oldPassword !== initialPassword ||
    report.changeTypedValues.newPassword !== updatedPassword ||
    report.changeTypedValues.numeric !== updatedPin
  ) {
    throw new Error(`Typed change-password values mismatch: ${JSON.stringify(report.changeTypedValues)}`);
  }

  // 7. Submit change password and assert 200 OK + Chinese success message.
  const [chgRes] = await Promise.all([
    page.waitForResponse(
      (res) => res.url().includes("/api/auth/change-password") && res.request().method() === "POST",
      { timeout: 15000 },
    ),
    page.locator('[data-testid="auth-chg-submit"]').click(),
  ]);
  const chgJson = await chgRes.json().catch(() => null);
  report.changeResponse = { status: chgRes.status(), body: chgJson };

  await page.waitForFunction(
    () => {
      const el = document.querySelector('[data-testid="auth-feedback"]');
      return Boolean(el && el.textContent && el.textContent.trim().length > 0);
    },
    null,
    { timeout: 10000 },
  );
  report.changeFeedback = await page.evaluate(() => {
    const el = document.querySelector('[data-testid="auth-feedback"]');
    return {
      text: el?.textContent?.trim() || "",
      className: el?.className || "",
    };
  });

  report.glErrorTotal = await page.evaluate(() =>
    typeof window.Module?._wyd_d3d9_gl_error_total === "function"
      ? window.Module._wyd_d3d9_gl_error_total()
      : null,
  );

  await context.close();
} catch (err) {
  report.error = err?.message || String(err);
} finally {
  await browser.close();
  if (accountCreated) {
    report.cleanup = cleanupSyntheticAccount(username);
  }
}

const localizationOk =
  Boolean(report.localization) &&
  report.localization.title.includes("中文版") &&
  report.localization.displaySummary.includes("显示设置") &&
  report.localization.dockAccountLabel === "账号" &&
  report.localization.locale === "zh";

report.ok =
  report.error === null &&
  localizationOk &&
  report.selectCharState?.gameState === 5 &&
  report.selectCharState?.demoSelectionUnlocked === true &&
  (report.selectCharState?.rafFramesObserved || 0) >= 2 &&
  report.focusCheckRegister?.tagName === "INPUT" &&
  report.focusCheckRegister?.testId === "auth-reg-username" &&
  report.focusCheckRegister?.bodyHasPanelOpen === true &&
  (report.focusCheckRegister?.framesHeld || 0) >= 3 &&
  (report.focusCheckRegister?.elapsedMs || 0) >= 500 &&
  report.registerTypedValues?.username === username &&
  report.registerTypedValues?.password === initialPassword &&
  report.registerTypedValues?.confirm === initialPassword &&
  report.registerTypedValues?.numeric === initialPin &&
  report.registerResponse?.status === 201 &&
  report.registerFeedback?.text?.includes("注册成功") === true &&
  report.registerFeedback?.text?.includes(username) === true &&
  report.focusCheckChange?.tagName === "INPUT" &&
  report.focusCheckChange?.testId === "auth-chg-username" &&
  report.changeTypedValues?.username === username &&
  report.changeTypedValues?.oldPassword === initialPassword &&
  report.changeTypedValues?.newPassword === updatedPassword &&
  report.changeTypedValues?.numeric === updatedPin &&
  report.changeResponse?.status === 200 &&
  report.changeFeedback?.text?.includes("密码修改成功") === true &&
  report.changeFeedback?.text?.includes(username) === true &&
  report.glErrorTotal === 0 &&
  consoleErrors.length === 0 &&
  pageErrors.length === 0 &&
  report.cleanup?.ok === true;

console.log(JSON.stringify(report, null, 2));
process.exit(report.ok ? 0 : 1);
