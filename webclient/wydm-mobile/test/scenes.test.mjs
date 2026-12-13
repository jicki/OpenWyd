import test from "node:test";
import assert from "node:assert/strict";

import { createFakeDom } from "./_dom_mock.mjs";
import { createMockGameBridge } from "../bridge/mock_bridge.mjs";
import { resolveUiMode, mountWydMMobileApp } from "../index.mjs";
import { createLoginScene } from "../scenes/login_scene.mjs";
import { createSelectCharScene } from "../scenes/select_char_scene.mjs";

test("resolveUiMode: defaults to mobile on desktop and mobile UAs, honors ?ui=classic and localStorage", () => {
  const desktop = createFakeDom({
    href: "http://10.24.96.74:9090/",
    userAgent: "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 Chrome/130.0.0.0 Safari/537.36",
  });
  assert.equal(resolveUiMode(desktop.win), "mobile");

  const phone = createFakeDom({
    href: "http://10.24.96.74:9090/",
    userAgent: "Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X) Mobile/15E148",
  });
  assert.equal(resolveUiMode(phone.win), "mobile");

  const classicQuery = createFakeDom({
    href: "http://10.24.96.74:9090/?ui=classic",
    userAgent: "Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X)",
  });
  assert.equal(resolveUiMode(classicQuery.win), "classic");

  desktop.win.localStorage.setItem("openwyd.uiMode", "classic");
  assert.equal(resolveUiMode(desktop.win), "classic");

  const mobileOverride = createFakeDom({
    href: "http://10.24.96.74:9090/?ui=mobile",
  });
  mobileOverride.win.localStorage.setItem("openwyd.uiMode", "classic");
  assert.equal(resolveUiMode(mobileOverride.win), "mobile");
});

test("select_char_scene: tiered PIN modal only appears when needsPinUnlock === true", () => {
  const { doc } = createFakeDom();
  const bridge = createMockGameBridge({
    state: {
      scene: "selectchar",
      needsPinUnlock: true,
      charSlots: [
        { slot: 0, name: "阿米亚战神", level: 45, classId: 4, classMaster: 2 },
        { slot: 1, name: "", level: 0, classId: 0, classMaster: 0 },
        { slot: 2, name: "", level: 0, classId: 0, classMaster: 0 },
        { slot: 3, name: "", level: 0, classId: 0, classMaster: 0 },
      ],
    },
  });

  const scene = createSelectCharScene({ rootDocument: doc, bridge });
  doc.body.appendChild(scene.root);
  scene.render(bridge.getSnapshot());

  const slots = scene.root.querySelectorAll("[data-char-slot]");
  assert.equal(slots.length, 4);

  // When needsPinUnlock === true, clicking Enter opens the 6-digit PIN modal instead of entering directly.
  const enterBtn = scene.root.querySelector('[data-action="enter-world"]');
  enterBtn.click();
  const pinModal = scene.root.querySelector('[data-modal="pin-unlock"]');
  assert.equal(pinModal.hidden, false);
  assert.equal(bridge.calls.filter((c) => c.method === "selectChar").length, 0);

  const pinInput = scene.root.querySelector('[data-field="pin-input"]');
  pinInput.value = "123456";
  const pinForm = scene.root.querySelector('[data-form="pin-unlock"]');
  pinForm.dispatchEvent({ type: "submit" });
  assert.deepEqual(bridge.calls[0], { method: "submitPin", args: ["123456"] });

  // When needsPinUnlock === false (new/demo/empty-hash account), enters directly with no PIN modal.
  bridge.pushPatch({ state: { needsPinUnlock: false } });
  scene.render(bridge.getSnapshot());
  assert.equal(pinModal.hidden, true);
  enterBtn.click();
  assert.deepEqual(bridge.calls[1], { method: "selectChar", args: [0] });

  scene.dispose();
});

test("select_char_scene: CreateChar supports all 5 classes including Warrior (4) and ignores Enter during IME composition", () => {
  const { doc } = createFakeDom();
  const bridge = createMockGameBridge({
    state: {
      scene: "selectchar",
      needsPinUnlock: false,
      charSlots: [
        { slot: 0, name: "", level: 0, classId: 0, classMaster: 0 },
        { slot: 1, name: "", level: 0, classId: 0, classMaster: 0 },
        { slot: 2, name: "", level: 0, classId: 0, classMaster: 0 },
        { slot: 3, name: "", level: 0, classId: 0, classMaster: 0 },
      ],
    },
  });

  const scene = createSelectCharScene({ rootDocument: doc, bridge });
  doc.body.appendChild(scene.root);
  scene.render(bridge.getSnapshot());

  const openCreateBtn = scene.root.querySelector('[data-action="open-create-char"]');
  openCreateBtn.click();

  const classBtns = scene.root.querySelectorAll("[data-class-id]");
  assert.equal(classBtns.length, 5);
  const warriorBtn = scene.root.querySelector('[data-class-id="4"]');
  assert.ok(warriorBtn, "Warrior class button (classId=4) must exist");
  assert.ok(warriorBtn.textContent.includes("战神"));
  warriorBtn.click();

  const nameInput = scene.root.querySelector('[data-field="create-char-name"]');
  nameInput.value = "铁血战神";

  // Enter during IME composition must NOT submit character creation.
  nameInput.dispatchEvent({ type: "compositionstart" });
  nameInput.dispatchEvent({ type: "keydown", key: "Enter", code: "Enter", isComposing: true });
  assert.equal(bridge.calls.filter((c) => c.method === "createChar").length, 0);
  nameInput.dispatchEvent({ type: "compositionend" });

  const createForm = scene.root.querySelector('[data-form="create-char"]');
  createForm.dispatchEvent({ type: "submit" });
  assert.deepEqual(bridge.calls[0], { method: "createChar", args: [0, "铁血战神", 4] });

  scene.dispose();
});

test("login_scene & mountWydMMobileApp: submits login, respects IME, and switches scenes cleanly", () => {
  const { doc, win } = createFakeDom();
  const bridge = createMockGameBridge({
    state: {
      scene: "selectserver",
      servers: [{ id: 0, name: "阿米亚一区", host: "tmsrv" }],
    },
  });

  const app = mountWydMMobileApp({ rootDocument: doc, targetWindow: win, bridge });
  assert.ok(bridge.calls.some((c) => c.method === "setUiChromeMode" && c.args[0] === 1));

  const loginRoot = doc.querySelector('[data-scene-root="login"]');
  const selCharRoot = doc.querySelector('[data-scene-root="selectchar"]');
  const fieldRoot = doc.querySelector('[data-scene-hud="field"]');
  assert.equal(loginRoot.hidden, false);
  assert.equal(selCharRoot.hidden, true);
  assert.equal(fieldRoot.hidden, true);

  const accInput = loginRoot.querySelector('[data-field="login-account"]');
  const pwInput = loginRoot.querySelector('[data-field="login-password"]');
  accInput.value = "OPENWYD01";
  pwInput.value = "TEST1234";
  const loginForm = loginRoot.querySelector('[data-form="login"]');
  loginForm.dispatchEvent({ type: "submit" });
  const loginCall = bridge.calls.find((c) => c.method === "login");
  assert.ok(loginCall);
  assert.equal(loginCall.args[0].account, "OPENWYD01");
  assert.equal(loginCall.args[0].password, "TEST1234");

  // Transition to selectChar (camelCase from WASM bridge) and field
  bridge.pushPatch({ state: { scene: "selectChar" } });
  assert.equal(loginRoot.hidden, true);
  assert.equal(selCharRoot.hidden, false);
  assert.equal(fieldRoot.hidden, true);

  bridge.pushPatch({ state: { scene: "selectchar" } });
  assert.equal(loginRoot.hidden, true);
  assert.equal(selCharRoot.hidden, false);
  assert.equal(fieldRoot.hidden, true);

  bridge.pushPatch({ state: { scene: "field", player: { name: "战神", level: 10, classId: 4 } } });
  assert.equal(loginRoot.hidden, true);
  assert.equal(selCharRoot.hidden, true);
  assert.equal(fieldRoot.hidden, false);

  // Direct login_scene sanity
  const standalone = createLoginScene({ rootDocument: doc, bridge });
  assert.ok(standalone.root);
  standalone.dispose();
  app.dispose();
});
