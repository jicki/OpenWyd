import {
  BRIDGE_VERSION,
  createDefaultSnapshot,
  normalizeSnapshot,
} from "./game_bridge.mjs";

const utf8Encoder = new TextEncoder();

function readStringReturn(mod, raw) {
  if (typeof raw === "string") return raw;
  if (typeof raw === "number" && raw > 0 && mod && typeof mod.UTF8ToString === "function") {
    return mod.UTF8ToString(raw >>> 0);
  }
  return null;
}

function readJsonExport(mod, fnName, ...args) {
  if (!mod || typeof mod[fnName] !== "function") return { ok: false, value: null };
  try {
    const raw = mod[fnName](...args);
    const jsonStr = readStringReturn(mod, raw);
    if (!jsonStr) return { ok: false, value: null };
    const parsed = JSON.parse(jsonStr);
    if (!parsed || typeof parsed !== "object") return { ok: false, value: null };
    return { ok: true, value: parsed };
  } catch {
    return { ok: false, value: null };
  }
}

function withUtf8Args(mod, strings, callback) {
  const canAlloc =
    mod &&
    typeof mod._malloc === "function" &&
    typeof mod._free === "function" &&
    (typeof mod.stringToUTF8 === "function" || mod.HEAPU8 instanceof Uint8Array);

  if (!canAlloc) {
    return callback(strings.map((s) => String(s ?? "")));
  }

  const ptrs = [];
  try {
    for (const s of strings) {
      const text = String(s ?? "");
      const byteLen = utf8Encoder.encode(text).length + 1;
      const ptr = mod._malloc(byteLen);
      if (!ptr) {
        return 0;
      }
      ptrs.push(ptr);
      if (typeof mod.stringToUTF8 === "function") {
        mod.stringToUTF8(text, ptr, byteLen);
      } else {
        const bytes = utf8Encoder.encode(text);
        mod.HEAPU8.set(bytes, ptr);
        mod.HEAPU8[ptr + bytes.length] = 0;
      }
    }
    return callback(ptrs);
  } finally {
    for (const ptr of ptrs) {
      try {
        mod._free(ptr);
      } catch {
        // ignore free failures during teardown
      }
    }
  }
}

export function createWasmGameBridge({ getModule, pollHz = 12, autoStart = true } = {}) {
  const listeners = new Set();
  let snapshot = createDefaultSnapshot();
  let chatHistory = [];
  let lastChatSeq = 0;
  let timerId = null;
  let disposed = false;

  function resolveModule() {
    if (typeof getModule !== "function") return null;
    try {
      return getModule() || null;
    } catch {
      return null;
    }
  }

  function notify() {
    for (const fn of listeners) {
      try {
        fn(snapshot);
      } catch {
        // isolate subscriber errors
      }
    }
  }

  function pollNow() {
    if (disposed) return snapshot;
    const mod = resolveModule();
    if (!mod) {
      snapshot = createDefaultSnapshot();
      notify();
      return snapshot;
    }

    const stRes = readJsonExport(mod, "_wyd_bridge_get_state_json");
    if (!stRes.ok) {
      snapshot = createDefaultSnapshot();
      notify();
      return snapshot;
    }

    const cbRes = readJsonExport(mod, "_wyd_bridge_get_combat_json");
    const invRes = readJsonExport(mod, "_wyd_bridge_get_inventory_json");
    const skRes = readJsonExport(mod, "_wyd_bridge_get_skills_json");
    const npcRes = readJsonExport(mod, "_wyd_bridge_get_npc_dialog_json");
    const chatRes = readJsonExport(mod, "_wyd_bridge_get_chat_json", lastChatSeq >>> 0);
    const questRes = readJsonExport(mod, "_wyd_bridge_get_quests_json");
    const mailRes = readJsonExport(mod, "_wyd_bridge_get_mail_json");

    if (chatRes.ok && chatRes.value) {
      const nextLastSeq = Number(chatRes.value.lastSeq || 0);
      if (nextLastSeq < lastChatSeq) {
        chatHistory = [];
        lastChatSeq = 0;
      }
      if (Array.isArray(chatRes.value.messages) && chatRes.value.messages.length > 0) {
        for (const msg of chatRes.value.messages) {
          if (msg && Number(msg.seq || 0) > lastChatSeq) {
            chatHistory.push(msg);
          }
        }
        if (chatHistory.length > 60) {
          chatHistory = chatHistory.slice(chatHistory.length - 60);
        }
      }
      if (nextLastSeq > lastChatSeq) {
        lastChatSeq = nextLastSeq;
      }
    }

    snapshot = normalizeSnapshot({
      ready: true,
      updatedAt: Date.now(),
      state: stRes.value,
      combat: cbRes.ok ? cbRes.value : snapshot.combat,
      inventory: invRes.ok ? invRes.value : snapshot.inventory,
      skills: skRes.ok ? skRes.value : snapshot.skills,
      npcDialog: npcRes.ok ? npcRes.value : snapshot.npcDialog,
      chat: { lastSeq: lastChatSeq, messages: chatHistory.slice() },
      quests: questRes.ok ? questRes.value : { active: null, completedCount: 0 },
      mail: mailRes.ok ? mailRes.value : snapshot.mail,
    });

    notify();
    return snapshot;
  }

  function callBool(fnName, ...args) {
    const mod = resolveModule();
    if (!mod || typeof mod[fnName] !== "function") return false;
    try {
      return Number(mod[fnName](...args)) !== 0;
    } catch {
      return false;
    }
  }

  function callNumber(fnName, ...args) {
    const mod = resolveModule();
    if (!mod || typeof mod[fnName] !== "function") return 0;
    try {
      const res = Number(mod[fnName](...args));
      return Number.isFinite(res) ? res : 0;
    } catch {
      return 0;
    }
  }

  if (autoStart && pollHz > 0) {
    const intervalMs = Math.max(16, Math.round(1000 / pollHz));
    timerId = setInterval(pollNow, intervalMs);
  }

  return {
    version: BRIDGE_VERSION,

    subscribe(fn) {
      if (typeof fn !== "function") return () => {};
      listeners.add(fn);
      return () => listeners.delete(fn);
    },

    getSnapshot() {
      return snapshot;
    },

    pollNow,

    setUiChromeMode(mode) {
      const mod = resolveModule();
      if (!mod || typeof mod._wyd_set_ui_chrome_mode !== "function") return false;
      try {
        mod._wyd_set_ui_chrome_mode(mode ? 1 : 0);
        return true;
      } catch {
        return false;
      }
    },

    setPowerSaveFps(fps) {
      const mod = resolveModule();
      if (!mod || typeof mod._wyd_set_power_save_fps !== "function") return false;
      try {
        mod._wyd_set_power_save_fps(Math.max(0, Math.min(60, fps | 0)));
        return true;
      } catch {
        return false;
      }
    },

    setMoveVector(dx, dy) {
      return callBool("_wyd_mobile_set_move_vector", Number(dx) || 0, Number(dy) || 0);
    },

    moveTo(x, y) {
      return callBool("_wyd_mobile_move_to", x | 0, y | 0);
    },

    stopAutoMove() {
      return callBool("_wyd_mobile_stop_auto_move");
    },

    lockTarget(entityIdOrNearest = 0, cycleNext = false) {
      return callNumber("_wyd_mobile_lock_target", entityIdOrNearest | 0, cycleNext ? 1 : 0);
    },

    basicAttack() {
      return callBool("_wyd_mobile_basic_attack");
    },

    castSkill(slotIndex) {
      return callBool("_wyd_mobile_cast_skill", slotIndex | 0);
    },

    castTranscendence() {
      return callBool("_wyd_mobile_cast_transcendence");
    },

    usePotion(kind = 0) {
      return callBool("_wyd_mobile_use_potion", kind ? 1 : 0);
    },

    interactNpc(npcId = 0) {
      return callBool("_wyd_mobile_interact_npc", npcId | 0);
    },

    shopBuy(shopSlot) {
      return callBool("_wyd_mobile_shop_buy", shopSlot | 0);
    },

    shopClose() {
      return callBool("_wyd_mobile_shop_close");
    },

    inventoryAction(action, slot, targetSlot = -1) {
      return callBool("_wyd_mobile_inventory_action", action | 0, slot | 0, targetSlot | 0);
    },

    sendChat(channel, text) {
      const mod = resolveModule();
      if (!mod || typeof mod._wyd_mobile_send_chat !== "function") return false;
      const clean = String(text ?? "").trim();
      if (!clean) return false;
      try {
        return withUtf8Args(mod, [clean], ([ptr]) => Number(mod._wyd_mobile_send_chat(channel | 0, ptr)) !== 0);
      } catch {
        return false;
      }
    },

    login({ account = "", password = "", serverGroup = 0, serverIndex = 1 } = {}) {
      const mod = resolveModule();
      if (!mod || typeof mod._wyd_mobile_login !== "function") return false;
      try {
        return withUtf8Args(mod, [account, password], ([accPtr, pwPtr]) =>
          Number(mod._wyd_mobile_login(accPtr, pwPtr, serverGroup | 0, serverIndex | 0)) !== 0
        );
      } catch {
        return false;
      }
    },

    selectChar(slot) {
      return callBool("_wyd_mobile_select_char", slot | 0);
    },

    createChar(slot, name, classId) {
      const mod = resolveModule();
      if (!mod || typeof mod._wyd_mobile_create_char !== "function") return false;
      const clean = String(name ?? "").trim();
      if (!clean) return false;
      try {
        return withUtf8Args(mod, [clean], ([namePtr]) =>
          Number(mod._wyd_mobile_create_char(slot | 0, namePtr, classId | 0)) !== 0
        );
      } catch {
        return false;
      }
    },

    submitPin(pin6) {
      const mod = resolveModule();
      if (!mod || typeof mod._wyd_mobile_submit_pin !== "function") return false;
      const clean = String(pin6 ?? "").trim();
      if (!clean) return false;
      try {
        return withUtf8Args(mod, [clean], ([pinPtr]) =>
          Number(mod._wyd_mobile_submit_pin(pinPtr)) !== 0
        );
      } catch {
        return false;
      }
    },

    sendQuestAction(action, questId = 0, param = 0) {
      return callBool("_wyd_mobile_quest_action", action | 0, questId | 0, param | 0);
    },

    sendMailAction(action, mailId = 0) {
      return callBool("_wyd_mobile_mail_action", action | 0, mailId | 0);
    },

    setAutoHuntConfig({
      enabled = false,
      hpPct = 50,
      mpPct = 30,
      radius = 10,
      intervalMs = 600,
      potionCooldownMs = 1500,
      autoUseSkill = true,
    } = {}) {
      return callBool(
        "_wyd_send_autohunt_config",
        enabled ? 1 : 0,
        hpPct | 0,
        mpPct | 0,
        radius | 0,
        intervalMs | 0,
        potionCooldownMs | 0,
        autoUseSkill ? 1 : 0
      );
    },

    setSkillPreset(action, presetIndex, slots = [], name = "") {
      const mod = resolveModule();
      if (!mod || typeof mod._wyd_send_skill_preset_sync !== "function") return false;
      try {
        if ((action | 0) === 1) {
          return Number(mod._wyd_send_skill_preset_sync(1, presetIndex | 0, 0, 0, 0)) !== 0;
        }
        const safeSlots = Array.isArray(slots) ? slots.slice(0, 6).map((v) => v & 0xff) : [];
        if (typeof mod._malloc === "function" && typeof mod._free === "function" && mod.HEAPU8 instanceof Uint8Array) {
          const slotsPtr = mod._malloc(Math.max(1, safeSlots.length));
          try {
            for (let i = 0; i < safeSlots.length; i++) {
              mod.HEAPU8[slotsPtr + i] = safeSlots[i];
            }
            return withUtf8Args(mod, [name], ([namePtr]) =>
              Number(mod._wyd_send_skill_preset_sync(action | 0, presetIndex | 0, slotsPtr, safeSlots.length, namePtr)) !== 0
            );
          } finally {
            mod._free(slotsPtr);
          }
        }
        return Number(mod._wyd_send_skill_preset_sync(action | 0, presetIndex | 0, safeSlots, safeSlots.length, String(name))) !== 0;
      } catch {
        return false;
      }
    },

    enhanceEquip(carrySlot, useProtection, idempotencyKey) {
      const mod = resolveModule();
      if (!mod || typeof mod._wyd_send_equip_enhance_v2 !== "function") return false;
      try {
        return withUtf8Args(mod, [idempotencyKey || `enh-${Date.now()}`], ([keyPtr]) =>
          Number(mod._wyd_send_equip_enhance_v2(carrySlot | 0, useProtection ? 1 : 0, keyPtr)) !== 0
        );
      } catch {
        return false;
      }
    },

    transferEquip(sourceSlot, targetSlot, materialSlot, idempotencyKey) {
      const mod = resolveModule();
      if (!mod || typeof mod._wyd_send_equip_transfer !== "function") return false;
      try {
        return withUtf8Args(mod, [idempotencyKey || `xfer-${Date.now()}`], ([keyPtr]) =>
          Number(mod._wyd_send_equip_transfer(sourceSlot | 0, targetSlot | 0, materialSlot | 0, keyPtr)) !== 0
        );
      } catch {
        return false;
      }
    },

    sendSeasonProgressReq() {
      return callBool("_wyd_send_season_progress_req");
    },

    sendSeasonClaim(seasonId, tier, premiumTrack) {
      return callBool("_wyd_send_season_claim", seasonId >>> 0, tier | 0, premiumTrack ? 1 : 0);
    },

    sendRoyalArenaQueue(action) {
      return callBool("_wyd_send_royal_arena_queue", action | 0);
    },

    getProtocolState() {
      const mod = resolveModule();
      const res = readJsonExport(mod, "_wyd_get_protocol_state_json");
      return res.ok ? res.value : null;
    },

    dispose() {
      disposed = true;
      if (timerId !== null) {
        clearInterval(timerId);
        timerId = null;
      }
      listeners.clear();
    },
  };
}
