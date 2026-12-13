export const BRIDGE_VERSION = "1.0.0";

export function createDefaultState() {
  return {
    version: 1,
    scene: "none",
    sceneType: 0,
    chromeMode: 1,
    connected: false,
    needsPinUnlock: false,
    servers: [],
    charSlots: [],
    player: {
      name: "",
      level: 0,
      classId: 0,
      classMaster: 2,
      hp: 0,
      maxHp: 0,
      mp: 0,
      maxMp: 0,
      exp: 0,
      gold: 0,
      x: 0,
      y: 0,
      statPoints: 0,
      skillPoints: 0,
      zone: "Field",
      buffs: [],
    },
    autoHunt: {
      enabled: false,
      hpPct: 50,
      mpPct: 30,
      radius: 10,
      autoUseSkill: true,
    },
    autoMove: {
      active: false,
      targetX: 0,
      targetY: 0,
    },
  };
}

export function createDefaultCombat() {
  return {
    lockedTarget: null,
    nearbyEntities: [],
    activePreset: 0,
    skillSlots: [],
    transcendence: { skillId: 0, nextReadySec: 0 },
    hpPotionCount: 0,
    mpPotionCount: 0,
  };
}

export function createDefaultInventory() {
  return {
    equip: [],
    carry: [],
  };
}

export function createDefaultSkills() {
  return {
    classId: 0,
    skillPoints: 0,
    learnedMaskLo: 0,
    learnedMaskHi: 0,
    masteries: [0, 0, 0],
    skills: [],
  };
}

export function createDefaultNpcDialog() {
  return {
    open: false,
    npcId: 0,
    npcName: "",
    dialogText: "",
    shopType: 0,
    items: [],
  };
}

export function createDefaultChat() {
  return {
    lastSeq: 0,
    messages: [],
  };
}

export function createDefaultQuests() {
  return {
    active: null,
    completedCount: 0,
  };
}

export function createDefaultSnapshot() {
  return {
    version: BRIDGE_VERSION,
    ready: false,
    updatedAt: 0,
    state: createDefaultState(),
    combat: createDefaultCombat(),
    inventory: createDefaultInventory(),
    skills: createDefaultSkills(),
    npcDialog: createDefaultNpcDialog(),
    chat: createDefaultChat(),
    quests: createDefaultQuests(),
  };
}

function asArray(v) {
  return Array.isArray(v) ? v : [];
}

function asObject(v) {
  return v && typeof v === "object" && !Array.isArray(v) ? v : {};
}

export function normalizeSnapshot(raw) {
  const base = createDefaultSnapshot();
  if (!raw || typeof raw !== "object") return base;

  const st = asObject(raw.state);
  const pl = asObject(st.player);
  const ah = asObject(st.autoHunt);
  const am = asObject(st.autoMove);
  const cb = asObject(raw.combat);
  const tr = asObject(cb.transcendence);
  const inv = asObject(raw.inventory);
  const sk = asObject(raw.skills);
  const npc = asObject(raw.npcDialog);
  const ch = asObject(raw.chat);
  const qs = asObject(raw.quests);

  return {
    version: BRIDGE_VERSION,
    ready: Boolean(raw.ready),
    updatedAt: Number(raw.updatedAt || 0),
    state: {
      ...base.state,
      ...st,
      scene: typeof st.scene === "string" ? st.scene : base.state.scene,
      sceneType: Number.isFinite(Number(st.sceneType)) ? Number(st.sceneType) : 0,
      chromeMode: Number.isFinite(Number(st.chromeMode)) ? Number(st.chromeMode) : 1,
      connected: Boolean(st.connected),
      needsPinUnlock: Boolean(st.needsPinUnlock),
      servers: asArray(st.servers),
      charSlots: asArray(st.charSlots),
      player: {
        ...base.state.player,
        ...pl,
        name: typeof pl.name === "string" ? pl.name : "",
        zone: typeof pl.zone === "string" ? pl.zone : "Field",
        buffs: asArray(pl.buffs),
      },
      autoHunt: {
        ...base.state.autoHunt,
        ...ah,
        enabled: Boolean(ah.enabled),
      },
      autoMove: {
        ...base.state.autoMove,
        ...am,
        active: Boolean(am.active),
      },
    },
    combat: {
      ...base.combat,
      ...cb,
      lockedTarget: cb.lockedTarget && typeof cb.lockedTarget === "object" ? cb.lockedTarget : null,
      nearbyEntities: asArray(cb.nearbyEntities),
      skillSlots: asArray(cb.skillSlots),
      transcendence: { ...base.combat.transcendence, ...tr },
      hpPotionCount: Number(cb.hpPotionCount || 0),
      mpPotionCount: Number(cb.mpPotionCount || 0),
    },
    inventory: {
      equip: asArray(inv.equip),
      carry: asArray(inv.carry),
    },
    skills: {
      ...base.skills,
      ...sk,
      masteries: Array.isArray(sk.masteries) && sk.masteries.length === 3 ? sk.masteries : [0, 0, 0],
      skills: asArray(sk.skills),
    },
    npcDialog: {
      ...base.npcDialog,
      ...npc,
      open: Boolean(npc.open),
      items: asArray(npc.items),
    },
    chat: {
      lastSeq: Number(ch.lastSeq || 0),
      messages: asArray(ch.messages),
    },
    quests: {
      active: qs.active && typeof qs.active === "object" ? qs.active : null,
      completedCount: Number(qs.completedCount || 0),
    },
  };
}
