import { BRIDGE_VERSION, normalizeSnapshot } from "./game_bridge.mjs";

function deepMerge(target, patch) {
  if (!patch || typeof patch !== "object" || Array.isArray(patch)) return patch;
  const out = { ...(target && typeof target === "object" ? target : {}) };
  for (const [k, v] of Object.entries(patch)) {
    if (v && typeof v === "object" && !Array.isArray(v) && out[k] && typeof out[k] === "object" && !Array.isArray(out[k])) {
      out[k] = deepMerge(out[k], v);
    } else {
      out[k] = v;
    }
  }
  return out;
}

export function createMockGameBridge(initialState = {}) {
  const listeners = new Set();
  const calls = [];
  let snapshot = normalizeSnapshot({ ready: true, updatedAt: Date.now(), ...initialState });

  function notify() {
    for (const fn of listeners) {
      fn(snapshot);
    }
  }

  function record(method, args, returnValue = true) {
    calls.push({ method, args });
    return returnValue;
  }

  return {
    version: BRIDGE_VERSION,
    calls,

    subscribe(fn) {
      if (typeof fn !== "function") return () => {};
      listeners.add(fn);
      return () => listeners.delete(fn);
    },

    getSnapshot() {
      return snapshot;
    },

    pollNow() {
      notify();
      return snapshot;
    },

    pushPatch(patch) {
      snapshot = normalizeSnapshot(deepMerge(snapshot, { ...patch, ready: true, updatedAt: Date.now() }));
      notify();
      return snapshot;
    },

    setSnapshot(next) {
      snapshot = normalizeSnapshot({ ready: true, updatedAt: Date.now(), ...next });
      notify();
      return snapshot;
    },

    setUiChromeMode(mode) {
      snapshot = normalizeSnapshot(deepMerge(snapshot, { state: { chromeMode: mode ? 1 : 0 } }));
      notify();
      return record("setUiChromeMode", [mode ? 1 : 0], true);
    },
    setPowerSaveFps(fps) {
      return record("setPowerSaveFps", [fps], true);
    },
    setMoveVector(dx, dy) {
      return record("setMoveVector", [dx, dy], true);
    },
    moveTo(x, y) {
      return record("moveTo", [x, y], true);
    },
    stopAutoMove() {
      return record("stopAutoMove", [], true);
    },
    lockTarget(id = 0, cycleNext = false) {
      return record("lockTarget", [id, cycleNext], id || 1001);
    },
    basicAttack() {
      return record("basicAttack", [], true);
    },
    castSkill(slot) {
      return record("castSkill", [slot], true);
    },
    castTranscendence() {
      return record("castTranscendence", [], true);
    },
    usePotion(kind = 0) {
      return record("usePotion", [kind], true);
    },
    interactNpc(npcId = 0) {
      return record("interactNpc", [npcId], true);
    },
    shopBuy(slot) {
      return record("shopBuy", [slot], true);
    },
    shopClose() {
      return record("shopClose", [], true);
    },
    inventoryAction(action, slot, targetSlot = -1) {
      return record("inventoryAction", [action, slot, targetSlot], true);
    },
    sendChat(channel, text) {
      return record("sendChat", [channel, text], true);
    },
    login(creds) {
      return record("login", [creds], true);
    },
    selectChar(slot) {
      return record("selectChar", [slot], true);
    },
    createChar(slot, name, classId) {
      return record("createChar", [slot, name, classId], true);
    },
    submitPin(pin6) {
      return record("submitPin", [pin6], true);
    },
    sendQuestAction(action, questId = 0, param = 0) {
      return record("sendQuestAction", [action, questId, param], true);
    },
    sendMailAction(action, mailId = 0) {
      return record("sendMailAction", [action, mailId], true);
    },
    setAutoHuntConfig(cfg) {
      return record("setAutoHuntConfig", [cfg], true);
    },
    setSkillPreset(action, presetIndex, slots, name) {
      return record("setSkillPreset", [action, presetIndex, slots, name], true);
    },
    enhanceEquip(slot, useProtection, key) {
      return record("enhanceEquip", [slot, useProtection, key], true);
    },
    transferEquip(src, dst, mat, key) {
      return record("transferEquip", [src, dst, mat, key], true);
    },
    sendSeasonProgressReq() {
      return record("sendSeasonProgressReq", [], true);
    },
    sendSeasonClaim(seasonId, tier, premiumTrack) {
      return record("sendSeasonClaim", [seasonId, tier, premiumTrack], true);
    },
    sendRoyalArenaQueue(action) {
      return record("sendRoyalArenaQueue", [action], true);
    },
    getProtocolState() {
      return record("getProtocolState", [], null);
    },
    dispose() {
      listeners.clear();
    },
  };
}
