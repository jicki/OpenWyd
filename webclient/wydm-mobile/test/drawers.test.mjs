import test from "node:test";
import assert from "node:assert/strict";

import { createFakeDom } from "./_dom_mock.mjs";
import { createMockGameBridge } from "../bridge/mock_bridge.mjs";
import { createDrawerHost } from "../drawers/drawer_host.mjs";
import { createCharacterDrawer } from "../drawers/character_drawer.mjs";
import { createInventoryDrawer } from "../drawers/inventory_drawer.mjs";
import { createSkillsDrawer } from "../drawers/skills_drawer.mjs";
import { createNpcShopDrawer } from "../drawers/npc_shop_drawer.mjs";
import { createSettingsDrawer } from "../drawers/settings_drawer.mjs";
import { mountWydMMobileApp, UI_MODE_STORAGE_KEY } from "../index.mjs";

test("drawer_host: opening a new drawer closes the previous drawer and isolates pointer/keyboard events", () => {
  const { doc, win } = createFakeDom();
  let canvasPointerDown = 0;
  doc.body.addEventListener("pointerdown", () => {
    canvasPointerDown += 1;
  });

  const bridge = createMockGameBridge({
    state: {
      scene: "field",
      player: { name: "战神一号", level: 20, classId: 4, classMaster: 2, hp: 320, maxHp: 400, mp: 120, maxMp: 160, gold: 8888, statPoints: 5, skillPoints: 3 },
    },
    inventory: {
      equip: [{ slot: 6, id: 5401, name: "战神巨剑", level: 7 }],
      carry: [{ slot: 0, id: 400, name: "红药水", count: 10, level: 0 }],
    },
  });

  const host = createDrawerHost({ rootDocument: doc, targetWindow: win, bridge });
  doc.body.appendChild(host.root);
  host.render(bridge.getSnapshot());

  assert.equal(host.isOpen(), false);
  host.open("character");
  assert.equal(host.isOpen(), true);
  assert.equal(host.getActiveDrawer(), "character");

  // Pointer events inside drawer must not bleed to canvas
  const panel = host.root.querySelector(".wydm-drawer-panel");
  assert.ok(panel);
  const ev = panel.dispatchEvent({ type: "pointerdown", pointerId: 1, clientX: 50, clientY: 50 });
  assert.equal(ev.propagationStopped, true);
  assert.equal(canvasPointerDown, 0);

  // Opening inventory closes character (single active drawer)
  host.open("inventory");
  assert.equal(host.getActiveDrawer(), "inventory");
  const charSec = host.root.querySelector('[data-drawer-content="character"]');
  const invSec = host.root.querySelector('[data-drawer-content="inventory"]');
  assert.equal(charSec.hidden, true);
  assert.equal(invSec.hidden, false);

  host.close();
  assert.equal(host.isOpen(), false);
  host.dispose();
});

test("skills_drawer: Warrior displays all 3 Chinese masteries and binds skills to presets 1-3", () => {
  const { doc } = createFakeDom();
  const bridge = createMockGameBridge({
    state: { scene: "field", player: { name: "战神测试", level: 40, classId: 4, skillPoints: 12 } },
    skills: {
      classId: 4,
      masteries: [15, 10, 5],
      activePreset: 0,
      skills: [
        { id: 120, name: "裂地斩", mastery: 0, learned: true, mp: 12, cooldown: 2 },
        { id: 128, name: "盾击冲锋", mastery: 1, learned: true, mp: 18, cooldown: 4 },
        { id: 136, name: "战吼号令", mastery: 2, learned: false, mp: 25, cooldown: 8 },
      ],
    },
  });

  const drawer = createSkillsDrawer({ rootDocument: doc, bridge });
  doc.body.appendChild(drawer.root);
  drawer.render(bridge.getSnapshot());

  const text = drawer.root.textContent;
  assert.ok(text.includes("狂战士"), "must display 狂战士 mastery");
  assert.ok(text.includes("先锋卫"), "must display 先锋卫 mastery");
  assert.ok(text.includes("战神统帅"), "must display 战神统帅 mastery");

  // Switch to preset 2 (index 1) and bind skill 120
  const preset2Btn = drawer.root.querySelector('[data-preset-select="1"]');
  assert.ok(preset2Btn);
  preset2Btn.click();
  assert.equal(bridge.calls.some((c) => c.method === "setSkillPreset" && c.args[0] === 1 && c.args[1] === 1), true);

  const bindBtn = drawer.root.querySelector('[data-bind-skill="120"]');
  assert.ok(bindBtn);
  bindBtn.click();
  const saveCall = bridge.calls.find((c) => c.method === "setSkillPreset" && c.args[0] === 0 && c.args[1] === 1);
  assert.ok(saveCall, "must dispatch setSkillPreset save for preset index 1");
  assert.ok(Array.isArray(saveCall.args[2]) && saveCall.args[2].includes(120));

  drawer.dispose();
});

test("npc_shop_drawer: renders Warrior skill items 5460..5483 and triggers bridge.shopBuy(slot)", () => {
  const { doc } = createFakeDom();
  const bridge = createMockGameBridge({
    state: { scene: "field", player: { classId: 4, gold: 50000 } },
    npcDialog: {
      open: true,
      npcId: 3001,
      npcName: "战神导师",
      dialogText: "选择要学习的战神技能书",
      shopType: 3,
      items: [
        { slot: 0, id: 5460, name: "狂战斩技能书", price: 1000 },
        { slot: 1, id: 5472, name: "先锋冲锋技能书", price: 2500 },
        { slot: 2, id: 5483, name: "战神统帅秘典", price: 9000 },
      ],
    },
  });

  const drawer = createNpcShopDrawer({ rootDocument: doc, bridge });
  doc.body.appendChild(drawer.root);
  drawer.render(bridge.getSnapshot());

  const rows = drawer.root.querySelectorAll("[data-shop-slot]");
  assert.equal(rows.length, 3);
  assert.ok(drawer.root.textContent.includes("5460"));
  assert.ok(drawer.root.textContent.includes("5483"));

  const buyBtn = drawer.root.querySelector('[data-buy-slot="2"]');
  assert.ok(buyBtn);
  buyBtn.click();
  assert.deepEqual(bridge.calls[0], { method: "shopBuy", args: [2] });

  drawer.dispose();
});

test("settings_drawer: toggles bridge.setUiChromeMode(0)/(1) and persists openwyd.uiMode cleanly", () => {
  const { doc, win } = createFakeDom();
  const bridge = createMockGameBridge({ state: { scene: "field", chromeMode: 1 } });
  const switched = [];

  const drawer = createSettingsDrawer({
    rootDocument: doc,
    targetWindow: win,
    bridge,
    onSwitchUiMode: (mode) => switched.push(mode),
  });
  doc.body.appendChild(drawer.root);
  drawer.render(bridge.getSnapshot());

  const classicBtn = drawer.root.querySelector('[data-action="switch-ui-classic"]');
  assert.ok(classicBtn);
  classicBtn.click();
  assert.equal(win.localStorage.getItem(UI_MODE_STORAGE_KEY), "classic");
  assert.deepEqual(bridge.calls.at(-1), { method: "setUiChromeMode", args: [0] });
  assert.deepEqual(switched, ["classic"]);

  const mobileBtn = drawer.root.querySelector('[data-action="switch-ui-mobile"]');
  assert.ok(mobileBtn);
  mobileBtn.click();
  assert.equal(win.localStorage.getItem(UI_MODE_STORAGE_KEY), "mobile");
  assert.deepEqual(bridge.calls.at(-1), { method: "setUiChromeMode", args: [1] });
  assert.deepEqual(switched, ["classic", "mobile"]);

  drawer.dispose();
});

test("mountWydMMobileApp: wires default drawerHost and opens drawers from HUD", () => {
  const { doc, win } = createFakeDom();
  const bridge = createMockGameBridge({
    state: { scene: "field", player: { name: "默认抽屉", level: 5, classId: 4, hp: 100, maxHp: 100, mp: 50, maxMp: 50 } },
  });

  const app = mountWydMMobileApp({ rootDocument: doc, targetWindow: win, bridge });
  app.openDrawer("enhance");
  const enhanceSec = app.root.querySelector('[data-drawer-content="enhance"]');
  assert.ok(enhanceSec, "enhance drawer must be mounted by default");
  assert.equal(enhanceSec.hidden, false);

  app.openDrawer("season");
  assert.equal(enhanceSec.hidden, true);
  const seasonSec = app.root.querySelector('[data-drawer-content="season"]');
  assert.ok(seasonSec);
  assert.equal(seasonSec.hidden, false);

  app.dispose();
});
