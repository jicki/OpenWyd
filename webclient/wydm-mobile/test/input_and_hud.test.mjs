import test from "node:test";
import assert from "node:assert/strict";

import { createFakeDom } from "./_dom_mock.mjs";
import { createMockGameBridge } from "../bridge/mock_bridge.mjs";
import { createJoystick360 } from "../input/joystick_360.mjs";
import { createKeyboardMouseMapper } from "../input/keyboard_mouse_mapper.mjs";
import { createFieldHud, runQuestTrackerAction } from "../scenes/field_hud.mjs";
import { createPowerSaveOverlay } from "../scenes/power_save_overlay.mjs";

test("joystick_360: emits normalized diagonal (~0.707, ~-0.707) and resets to (0, 0) on release", () => {
  const { doc } = createFakeDom();
  const container = doc.createElement("div");
  container._rect = { left: 0, top: 0, width: 120, height: 120, right: 120, bottom: 120 };
  doc.body.appendChild(container);

  const emitted = [];
  const joy = createJoystick360({
    container,
    onVector: (dx, dy) => emitted.push([dx, dy]),
  });

  // Center is (60, 60). Dragging down-right (+40, +40) in screen coords -> dx > 0, dy < 0 (screen up is +Y).
  container.dispatchEvent({ type: "pointerdown", pointerId: 7, clientX: 60, clientY: 60 });
  container.dispatchEvent({ type: "pointermove", pointerId: 7, clientX: 100, clientY: 100 });
  // Ignore unrelated second pointer
  container.dispatchEvent({ type: "pointermove", pointerId: 99, clientX: 0, clientY: 0 });
  container.dispatchEvent({ type: "pointerup", pointerId: 7, clientX: 100, clientY: 100 });

  assert.ok(emitted.length >= 2);
  const moveVec = emitted[emitted.length - 2];
  assert.ok(Math.abs(moveVec[0] - Math.SQRT1_2) < 0.03, `expected dx ~0.707, got ${moveVec[0]}`);
  assert.ok(Math.abs(moveVec[1] - -Math.SQRT1_2) < 0.03, `expected dy ~-0.707, got ${moveVec[1]}`);
  assert.deepEqual(emitted[emitted.length - 1], [0, 0]);
  joy.dispose();
});

test("keyboard_mouse_mapper: maps KeyD/Tab/Space/1..6 and suppresses during input focus or IME composition", () => {
  const { doc, win } = createFakeDom();
  const bridge = createMockGameBridge({ state: { scene: "field" } });
  const mapper = createKeyboardMouseMapper({ targetWindow: win, bridge });

  win.dispatchEvent({ type: "keydown", code: "KeyD", key: "d", isComposing: false });
  assert.deepEqual(bridge.calls[0], { method: "setMoveVector", args: [1, 0] });

  win.dispatchEvent({ type: "keydown", code: "Tab", key: "Tab", isComposing: false });
  assert.deepEqual(bridge.calls[1], { method: "lockTarget", args: [0, true] });

  win.dispatchEvent({ type: "keydown", code: "Space", key: " ", isComposing: false });
  assert.deepEqual(bridge.calls[2], { method: "basicAttack", args: [] });

  win.dispatchEvent({ type: "keydown", code: "Digit3", key: "3", isComposing: false });
  assert.deepEqual(bridge.calls[3], { method: "castSkill", args: [2] });

  const callsBeforeSuppress = bridge.calls.length;

  // IME composing must suppress combat/movement hotkeys
  win.dispatchEvent({ type: "keydown", code: "KeyW", key: "w", isComposing: true });
  win.dispatchEvent({ type: "keydown", code: "Space", key: " ", keyCode: 229 });
  assert.equal(bridge.calls.length, callsBeforeSuppress);

  // Focused <input> must suppress hotkeys
  const input = doc.createElement("input");
  doc.body.appendChild(input);
  input.focus();
  win.dispatchEvent({ type: "keydown", code: "KeyA", key: "a", target: input, isComposing: false });
  win.dispatchEvent({ type: "keydown", code: "Tab", key: "Tab", target: input, isComposing: false });
  assert.equal(bridge.calls.length, callsBeforeSuppress);

  mapper.dispose();
});

test("field_hud: HUD pointer events call stopPropagation() and never bleed clicks to canvas", () => {
  const { doc } = createFakeDom();
  let canvasPointerDownCount = 0;
  doc.body.addEventListener("pointerdown", () => {
    canvasPointerDownCount++;
  });

  const bridge = createMockGameBridge({
    state: {
      scene: "field",
      player: { name: "战神一号", level: 12, classId: 4, hp: 420, maxHp: 500, mp: 180, maxMp: 200, x: 2100, y: 2100, zone: "Armia" },
    },
    combat: { hpPotionCount: 10, mpPotionCount: 5, skillSlots: [{ slot: 0, skillId: 120, cooldownMs: 0, cooldownTotalMs: 2000, mana: 15 }] },
  });

  const opened = [];
  const hud = createFieldHud({
    rootDocument: doc,
    bridge,
    onOpenDrawer: (name) => opened.push(name),
    onTogglePowerSave: () => {},
  });
  hud.render(bridge.getSnapshot());

  const attackBtn = hud.root.querySelector('[data-action="basic-attack"]');
  assert.ok(attackBtn, "basic attack button should exist");
  const ev = attackBtn.dispatchEvent({ type: "pointerdown", pointerId: 1, clientX: 10, clientY: 10 });
  assert.equal(ev.propagationStopped, true);
  assert.equal(canvasPointerDownCount, 0);

  attackBtn.click();
  assert.ok(bridge.calls.some((c) => c.method === "basicAttack"));

  const menuBtn = hud.root.querySelector('[data-action="open-drawer-menu"]');
  assert.ok(menuBtn);
  menuBtn.click();
  assert.ok(opened.length >= 1);

  hud.dispose();
});

test("power_save_overlay: throttles FPS to 15 on enter and restores 0 on unlock", () => {
  const { doc } = createFakeDom();
  const bridge = createMockGameBridge({
    state: {
      scene: "field",
      player: { hp: 300, maxHp: 400, mp: 100, maxMp: 200, exp: 1000, gold: 500 },
    },
  });

  const overlay = createPowerSaveOverlay({ rootDocument: doc, bridge });
  assert.equal(overlay.isActive(), false);

  overlay.enter();
  assert.equal(overlay.isActive(), true);
  assert.deepEqual(bridge.calls[0], { method: "setPowerSaveFps", args: [15] });

  overlay.unlock();
  assert.equal(overlay.isActive(), false);
  assert.deepEqual(bridge.calls[1], { method: "setPowerSaveFps", args: [0] });

  overlay.dispose();
});

test("field_hud: runQuestTrackerAction dispatches claim, warp, talk, hunt, and drawer", () => {
  const bridge = createMockGameBridge({
    state: { scene: "field", player: { x: 2100, y: 2100 } },
  });
  const drawers = [];

  assert.equal(
    runQuestTrackerAction({ bridge, quest: { questId: 1, status: 1, objectiveType: 0 } }),
    "claim"
  );
  assert.deepEqual(bridge.calls.at(-1), { method: "sendQuestAction", args: [3, 1, 0] });

  assert.equal(
    runQuestTrackerAction({
      bridge,
      quest: { questId: 6, status: 0, objectiveType: 1, warpAllowed: true, targetX: 2210, targetY: 2040 },
    }),
    "warp"
  );
  assert.deepEqual(bridge.calls.at(-1), { method: "sendQuestAction", args: [4, 6, 0] });

  assert.equal(
    runQuestTrackerAction({
      bridge,
      quest: { questId: 1, status: 0, objectiveType: 0, warpAllowed: false, targetX: 2112, targetY: 2100 },
    }),
    "talk"
  );
  assert.ok(bridge.calls.some((c) => c.method === "moveTo" && c.args[0] === 2112));
  assert.deepEqual(bridge.calls.at(-1), { method: "sendQuestAction", args: [2, 1, 0] });

  assert.equal(
    runQuestTrackerAction({
      bridge,
      quest: { questId: 2, status: 0, objectiveType: 1, warpAllowed: false, targetX: 2145, targetY: 2092 },
    }),
    "hunt"
  );
  assert.equal(bridge.calls.at(-1).method, "setAutoHuntConfig");
  assert.equal(bridge.calls.at(-1).args[0].enabled, true);

  assert.equal(
    runQuestTrackerAction({
      bridge,
      quest: { questId: 4, status: 0, objectiveType: 3 },
      onOpenDrawer: (id) => drawers.push(id),
    }),
    "drawer"
  );
  assert.deepEqual(drawers, ["enhance"]);
});

test("field_hud: hides .wydm-marquee-bar when feed empty and displays marquee + unread mail badge when present", async () => {
  const { doc } = createFakeDom();
  let announcements = [];
  const fetchImpl = async () => ({
    ok: true,
    async json() {
      return { config_version: 1, announcements, events: [] };
    },
  });

  const bridge = createMockGameBridge({
    state: { scene: "field", player: { name: "跑马灯测试", level: 10, classId: 4 } },
    mail: { unreadCount: 3, lastStatus: 0, mails: [] },
  });

  const opened = [];
  const hud = createFieldHud({
    rootDocument: doc,
    bridge,
    fetchImpl,
    onOpenDrawer: (id) => opened.push(id),
    onTogglePowerSave: () => {},
  });
  doc.body.appendChild(hud.root);
  hud.render(bridge.getSnapshot());

  const marquee = hud.root.querySelector(".wydm-marquee-bar");
  assert.ok(marquee, ".wydm-marquee-bar must exist");
  await hud.refreshLiveOpsFeed();
  assert.equal(marquee.hidden, true, "marquee must be hidden when no announcements exist");

  announcements = [{ id: 1, title: "全服公告", body: "双倍经验已开启", category: "marquee" }];
  await hud.refreshLiveOpsFeed();
  assert.equal(marquee.hidden, false, "marquee must show when marquee announcement is active");
  assert.ok(marquee.textContent.includes("双倍经验已开启"));

  const mailBtn = hud.root.querySelector('[data-action="open-drawer-mail"]');
  assert.ok(mailBtn, "mail quick button must exist");
  assert.ok(mailBtn.textContent.includes("3"), "mail button must show unread badge count");
  mailBtn.click();
  assert.deepEqual(opened, ["mail"]);

  hud.dispose();
});
