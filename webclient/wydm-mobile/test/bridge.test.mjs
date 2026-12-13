import test from "node:test";
import assert from "node:assert/strict";

import {
  BRIDGE_VERSION,
  createDefaultSnapshot,
  normalizeSnapshot,
} from "../bridge/game_bridge.mjs";
import { createWasmGameBridge } from "../bridge/wasm_bridge_adapter.mjs";
import { createMockGameBridge } from "../bridge/mock_bridge.mjs";

function createFakeEmscriptenModule(overrides = {}) {
  const heap = new Uint8Array(65536);
  let nextPtr = 1024;
  const freed = [];
  const calls = [];
  const encoder = new TextEncoder();
  const decoder = new TextDecoder();

  function allocString(str) {
    const bytes = encoder.encode(String(str));
    const ptr = nextPtr;
    nextPtr += bytes.length + 16;
    heap.set(bytes, ptr);
    heap[ptr + bytes.length] = 0;
    return ptr;
  }

  function readCString(ptr) {
    if (!ptr) return "";
    let end = ptr;
    while (end < heap.length && heap[end] !== 0) end++;
    return decoder.decode(heap.subarray(ptr, end));
  }

  const mod = {
    HEAPU8: heap,
    _malloc(size) {
      const ptr = nextPtr;
      nextPtr += Math.max(16, size + 8);
      return ptr;
    },
    _free(ptr) {
      freed.push(ptr);
    },
    stringToUTF8(str, outPtr, maxBytes) {
      const bytes = encoder.encode(String(str));
      const len = Math.min(bytes.length, Math.max(0, maxBytes - 1));
      heap.set(bytes.subarray(0, len), outPtr);
      heap[outPtr + len] = 0;
    },
    UTF8ToString(ptr) {
      return readCString(ptr);
    },
    _wyd_set_ui_chrome_mode(mode) {
      calls.push(["_wyd_set_ui_chrome_mode", mode]);
      return mode;
    },
    _wyd_get_ui_chrome_mode() {
      return 1;
    },
    _wyd_set_power_save_fps(fps) {
      calls.push(["_wyd_set_power_save_fps", fps]);
      return fps;
    },
    _wyd_bridge_get_state_json() {
      return allocString(
        JSON.stringify({
          version: 1,
          scene: "field",
          sceneType: 2,
          chromeMode: 1,
          connected: true,
          needsPinUnlock: false,
          servers: [{ group: 0, index: 1, host: "127.0.0.1" }],
          charSlots: [{ slot: 0, occupied: true, name: "战神一号", level: 12, coin: 5000, exp: 1200, face: 45 }],
          player: {
            name: "战神一号",
            level: 12,
            classId: 4,
            classMaster: 2,
            hp: 420,
            maxHp: 500,
            mp: 180,
            maxMp: 200,
            exp: 1200,
            gold: 5000,
            x: 2100,
            y: 2100,
            statPoints: 5,
            skillPoints: 3,
            zone: "Armia",
            buffs: [{ type: 1, level: 1, value: 10, time: 60 }],
          },
          autoHunt: { enabled: false, hpPct: 50, mpPct: 30, radius: 12, autoUseSkill: true },
          autoMove: { active: false, targetX: 0, targetY: 0 },
        })
      );
    },
    _wyd_bridge_get_combat_json() {
      return allocString(
        JSON.stringify({
          lockedTarget: { id: 1005, name: "哥布林", hp: 80, maxHp: 120, level: 5, x: 2105, y: 2102, isNpc: false },
          nearbyEntities: [{ id: 1005, name: "哥布林", hp: 80, maxHp: 120, x: 2105, y: 2102, dist: 5.4, isNpc: false, isHostile: true }],
          activePreset: 0,
          skillSlots: [{ slot: 0, skillId: 120, cooldownMs: 500, cooldownTotalMs: 2000, mana: 15 }],
          transcendence: { skillId: 143, nextReadySec: 0 },
          hpPotionCount: 12,
          mpPotionCount: 8,
        })
      );
    },
    _wyd_bridge_get_inventory_json() {
      return allocString(
        JSON.stringify({
          equip: [{ slot: 6, id: 5401, name: "战神巨剑", amount: 1, refine: 6, price: 1000, pos: 64 }],
          carry: [{ slot: 0, id: 400, name: "生命药水", amount: 12, refine: 0, price: 50, pos: 0 }],
        })
      );
    },
    _wyd_bridge_get_skills_json() {
      return allocString(
        JSON.stringify({
          classId: 4,
          skillPoints: 3,
          learnedMaskLo: 1,
          learnedMaskHi: 0,
          masteries: [20, 10, 5],
          skills: [{ index: 0, skillId: 120, learned: true, mana: 15, delay: 2, name: "重斩" }],
        })
      );
    },
    _wyd_bridge_get_npc_dialog_json() {
      return allocString(
        JSON.stringify({
          open: true,
          npcId: 1100,
          npcName: "战神导师",
          dialogText: "欢迎",
          shopType: 3,
          items: [{ slot: 0, id: 5460, price: 1000, name: "狂暴技能书" }],
        })
      );
    },
    _wyd_bridge_get_chat_json(sinceSeq) {
      calls.push(["_wyd_bridge_get_chat_json", sinceSeq]);
      return allocString(
        JSON.stringify({
          lastSeq: 2,
          messages: [
            { seq: 1, text: "[系统]> 欢迎来到 WYD M" },
            { seq: 2, text: "[战神一号]> 你好" },
          ],
        })
      );
    },
    _wyd_mobile_set_move_vector(dx, dy) {
      calls.push(["_wyd_mobile_set_move_vector", dx, dy]);
      return 1;
    },
    _wyd_mobile_move_to(x, y) {
      calls.push(["_wyd_mobile_move_to", x, y]);
      return 1;
    },
    _wyd_mobile_stop_auto_move() {
      calls.push(["_wyd_mobile_stop_auto_move"]);
      return 1;
    },
    _wyd_mobile_lock_target(id, cycle) {
      calls.push(["_wyd_mobile_lock_target", id, cycle]);
      return 1005;
    },
    _wyd_mobile_basic_attack() {
      calls.push(["_wyd_mobile_basic_attack"]);
      return 1;
    },
    _wyd_mobile_cast_skill(slot) {
      calls.push(["_wyd_mobile_cast_skill", slot]);
      return 1;
    },
    _wyd_mobile_cast_transcendence() {
      calls.push(["_wyd_mobile_cast_transcendence"]);
      return 1;
    },
    _wyd_mobile_use_potion(kind) {
      calls.push(["_wyd_mobile_use_potion", kind]);
      return 1;
    },
    _wyd_mobile_interact_npc(npcId) {
      calls.push(["_wyd_mobile_interact_npc", npcId]);
      return 1;
    },
    _wyd_mobile_shop_buy(slot) {
      calls.push(["_wyd_mobile_shop_buy", slot]);
      return 1;
    },
    _wyd_mobile_shop_close() {
      calls.push(["_wyd_mobile_shop_close"]);
      return 1;
    },
    _wyd_mobile_inventory_action(action, slot, targetSlot) {
      calls.push(["_wyd_mobile_inventory_action", action, slot, targetSlot]);
      return 1;
    },
    _wyd_mobile_send_chat(channel, ptr) {
      calls.push(["_wyd_mobile_send_chat", channel, readCString(ptr)]);
      return 1;
    },
    _wyd_mobile_login(accPtr, pwPtr, grp, idx) {
      calls.push(["_wyd_mobile_login", readCString(accPtr), readCString(pwPtr), grp, idx]);
      return 1;
    },
    _wyd_mobile_select_char(slot) {
      calls.push(["_wyd_mobile_select_char", slot]);
      return 1;
    },
    _wyd_mobile_create_char(slot, namePtr, classId) {
      calls.push(["_wyd_mobile_create_char", slot, readCString(namePtr), classId]);
      return 1;
    },
    _wyd_mobile_submit_pin(pinPtr) {
      calls.push(["_wyd_mobile_submit_pin", readCString(pinPtr)]);
      return 1;
    },
    _wyd_bridge_get_quests_json() {
      return allocString(
        JSON.stringify({
          active: { questId: 1, title: "初次报到", status: 0, progress: 0, targetCount: 1, targetX: 2100, targetY: 2100, objectiveType: 0, warpAllowed: false, rewardExp: 500, rewardGold: 1000 },
          completedCount: 0,
        })
      );
    },
    _wyd_mobile_quest_action(action, questId, param) {
      calls.push(["_wyd_mobile_quest_action", action, questId, param]);
      return 1;
    },
    ...overrides,
  };

  return { mod, calls, freed };
}

test("IGameBridge v1: polls normalized state/combat/inventory/skills/npcDialog/chat/quests snapshots", async () => {
  const { mod } = createFakeEmscriptenModule();
  const bridge = createWasmGameBridge({ getModule: () => mod, pollHz: 20 });
  assert.equal(bridge.version, BRIDGE_VERSION);
  assert.equal(BRIDGE_VERSION, "1.0.0");

  const received = [];
  const unsub = bridge.subscribe((snap) => received.push(snap));

  await new Promise((r) => setTimeout(r, 80));
  unsub();
  bridge.dispose();

  assert.ok(received.length >= 1, "expected at least one polled snapshot");
  const snap = received[received.length - 1];
  assert.equal(snap.ready, true);
  assert.equal(snap.state.scene, "field");
  assert.equal(snap.state.player.name, "战神一号");
  assert.equal(snap.state.player.classMaster, 2);
  assert.equal(snap.combat.lockedTarget.id, 1005);
  assert.equal(snap.inventory.equip.length, 1);
  assert.equal(snap.skills.classId, 4);
  assert.equal(snap.npcDialog.open, true);
  assert.equal(snap.chat.messages.length, 2);
  assert.equal(snap.quests.active.questId, 1);
});

test("IGameBridge v1: degrades gracefully when Module is null, exports missing, or JSON malformed", () => {
  const nullBridge = createWasmGameBridge({ getModule: () => null, autoStart: false });
  const nullSnap = nullBridge.pollNow();
  assert.equal(nullSnap.ready, false);
  assert.equal(nullSnap.state.scene, "none");
  assert.equal(nullBridge.basicAttack(), false);
  nullBridge.dispose();

  const { mod } = createFakeEmscriptenModule({
    _wyd_bridge_get_state_json: () => "{malformed-json",
    _wyd_bridge_get_quests_json: undefined,
  });
  const brokenBridge = createWasmGameBridge({ getModule: () => mod, autoStart: false });
  const snap = brokenBridge.pollNow();
  assert.equal(snap.ready, false);
  assert.deepEqual(snap.state.player.name, "");
  assert.equal(snap.quests.active, null);
  brokenBridge.dispose();

  const def = createDefaultSnapshot();
  assert.equal(normalizeSnapshot(null).version, def.version);
});

test("IGameBridge v1: marshals UTF-8 strings with _malloc/_free and forwards exact action args", () => {
  const { mod, calls, freed } = createFakeEmscriptenModule();
  const bridge = createWasmGameBridge({ getModule: () => mod, autoStart: false });

  assert.equal(bridge.setUiChromeMode(1), true);
  assert.equal(bridge.setPowerSaveFps(15), true);
  assert.equal(bridge.setMoveVector(0.5, -0.5), true);
  assert.equal(bridge.moveTo(2110, 2090), true);
  assert.equal(bridge.stopAutoMove(), true);
  assert.equal(bridge.lockTarget(0, true), 1005);
  assert.equal(bridge.basicAttack(), true);
  assert.equal(bridge.castSkill(2), true);
  assert.equal(bridge.castTranscendence(), true);
  assert.equal(bridge.usePotion(0), true);
  assert.equal(bridge.interactNpc(1100), true);
  assert.equal(bridge.shopBuy(3), true);
  assert.equal(bridge.shopClose(), true);
  assert.equal(bridge.inventoryAction(0, 4, 6), true);
  assert.equal(bridge.sendChat(0, "你好世界"), true);
  assert.equal(bridge.login({ account: "hero01", password: "secret", serverGroup: 0, serverIndex: 1 }), true);
  assert.equal(bridge.selectChar(1), true);
  assert.equal(bridge.createChar(0, "苍穹战神", 4), true);
  assert.equal(bridge.submitPin("123456"), true);
  assert.equal(bridge.sendQuestAction(3, 1, 0), true);

  assert.ok(freed.length >= 5, "expected all allocated UTF-8 string buffers to be freed");
  assert.deepEqual(
    calls.find((c) => c[0] === "_wyd_mobile_send_chat"),
    ["_wyd_mobile_send_chat", 0, "你好世界"]
  );
  assert.deepEqual(
    calls.find((c) => c[0] === "_wyd_mobile_login"),
    ["_wyd_mobile_login", "hero01", "secret", 0, 1]
  );
  assert.deepEqual(
    calls.find((c) => c[0] === "_wyd_mobile_create_char"),
    ["_wyd_mobile_create_char", 0, "苍穹战神", 4]
  );
  assert.deepEqual(
    calls.find((c) => c[0] === "_wyd_mobile_submit_pin"),
    ["_wyd_mobile_submit_pin", "123456"]
  );
  assert.deepEqual(
    calls.find((c) => c[0] === "_wyd_mobile_quest_action"),
    ["_wyd_mobile_quest_action", 3, 1, 0]
  );
  bridge.dispose();
});

test("IGameBridge v1: dispose stops polling timer and mock bridge matches contract", async () => {
  let pollCount = 0;
  const { mod } = createFakeEmscriptenModule({
    _wyd_bridge_get_state_json() {
      pollCount++;
      return JSON.stringify({ scene: "field", connected: true });
    },
  });
  const bridge = createWasmGameBridge({ getModule: () => mod, pollHz: 40 });
  await new Promise((r) => setTimeout(r, 60));
  bridge.dispose();
  const countAtDispose = pollCount;
  await new Promise((r) => setTimeout(r, 60));
  assert.equal(pollCount, countAtDispose, "no polls should occur after dispose()");

  const mock = createMockGameBridge({ state: { scene: "selectChar", needsPinUnlock: true } });
  assert.equal(mock.version, BRIDGE_VERSION);
  assert.equal(mock.getSnapshot().state.needsPinUnlock, true);
  let last = null;
  mock.subscribe((s) => {
    last = s;
  });
  mock.submitPin("654321");
  mock.pushPatch({ state: { needsPinUnlock: false } });
  assert.equal(last.state.needsPinUnlock, false);
  assert.equal(mock.calls[0].method, "submitPin");
  assert.deepEqual(mock.calls[0].args, ["654321"]);
  mock.dispose();
});

test("IGameBridge v1: normalizeSnapshot maps WASM server names, Warrior face->classId, non-empty inventory, and skill masteries", () => {
  const snap = normalizeSnapshot({
    ready: true,
    state: {
      scene: "selectChar",
      servers: [{ group: 0, index: 1, host: "tmsrv" }],
      charSlots: [
        { slot: 0, occupied: true, name: "战神测试", level: 0, face: 45 },
        { slot: 1, occupied: true, name: "圣骑测试", level: 10, face: 1 },
        { slot: 2, occupied: true, name: "猎手测试", level: 20, face: 31 },
      ],
    },
    inventory: {
      equip: [
        { slot: 0, id: 0, name: "", amount: 0, refine: 0 },
        { slot: 6, id: 5401, name: "战神巨剑", amount: 1, refine: 7 },
      ],
      carry: [
        { slot: 0, id: 400, name: "红药水", amount: 25, refine: 0 },
        { slot: 1, id: 0, name: "", amount: 0, refine: 0 },
      ],
    },
    skills: {
      classId: 4,
      masteries: [10, 20, 30],
      skills: [
        { index: 0, skillId: 104, learned: true, mana: 25, delay: 6, name: "狂野斩击" },
        { index: 8, skillId: 112, learned: false, mana: 30, delay: 8, name: "盾牌猛击" },
        { index: 16, skillId: 120, learned: false, mana: 45, delay: 12, name: "战神号令" },
      ],
    },
  });

  assert.equal(snap.state.servers[0].name, "阿米亚 1区 · 1服");
  assert.equal(snap.state.charSlots[0].classId, 4);
  assert.equal(snap.state.charSlots[1].classId, 0);
  assert.equal(snap.state.charSlots[2].classId, 3);
  assert.equal(snap.inventory.equip.length, 1);
  assert.equal(snap.inventory.equip[0].level, 7);
  assert.equal(snap.inventory.carry.length, 1);
  assert.equal(snap.inventory.carry[0].count, 25);
  assert.deepEqual(
    snap.skills.skills.map((s) => ({ id: s.id, mastery: s.mastery, mp: s.mp })),
    [
      { id: 104, mastery: 0, mp: 25 },
      { id: 112, mastery: 1, mp: 30 },
      { id: 120, mastery: 2, mp: 45 },
    ]
  );
});

test("IGameBridge v1: polls _wyd_bridge_get_mail_json and dispatches _wyd_mobile_mail_action(2, 42)", () => {
  const mailJson = JSON.stringify({
    unreadCount: 2,
    lastStatus: 0,
    mails: [
      {
        mailId: 42,
        title: "开服福利",
        body: "感谢支持！",
        read: false,
        claimed: false,
        hasAttachment: true,
        rewardExp: 1000,
        rewardGold: 5000,
        rewardItemId: 413,
        rewardItemQty: 2,
      },
    ],
  });
  const { mod, calls } = createFakeEmscriptenModule({
    _wyd_bridge_get_mail_json() {
      return mailJson;
    },
    _wyd_mobile_mail_action(action, mailId) {
      calls.push(["_wyd_mobile_mail_action", action, mailId]);
      return 1;
    },
  });

  const bridge = createWasmGameBridge({ getModule: () => mod, autoStart: false });
  const snap = bridge.pollNow();
  assert.equal(snap.mail.unreadCount, 2);
  assert.equal(snap.mail.lastStatus, 0);
  assert.equal(snap.mail.mails.length, 1);
  assert.equal(snap.mail.mails[0].mailId, 42);
  assert.equal(snap.mail.mails[0].title, "开服福利");

  assert.equal(bridge.sendMailAction(2, 42), true);
  assert.deepEqual(calls.at(-1), ["_wyd_mobile_mail_action", 2, 42]);
  bridge.dispose();
});
