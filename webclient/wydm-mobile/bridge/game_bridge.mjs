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

export function createDefaultMail() {
  return {
    unreadCount: 0,
    lastStatus: 0,
    mails: [],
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
    mail: createDefaultMail(),
  };
}

function asArray(v) {
  return Array.isArray(v) ? v : [];
}

function asObject(v) {
  return v && typeof v === "object" && !Array.isArray(v) ? v : {};
}

function deriveClassIdFromFace(face) {
  const f = Number(face);
  if (!Number.isFinite(f) || f <= 0) return 0;
  if (f === 45) return 4;
  const rem = f % 10;
  let cls = 2;
  if (rem === 1) {
    cls = Math.floor(f / 10);
  } else if (rem >= 6) {
    cls = rem - 6;
  }
  return cls >= 0 && cls <= 4 ? cls : 0;
}

function normalizeServer(s, idx) {
  if (!s || typeof s !== "object") return { id: idx, name: `阿米亚 ${idx + 1}服`, host: "" };
  const label =
    s.name && String(s.name).trim()
      ? String(s.name).trim()
      : s.group !== undefined || s.index !== undefined
        ? `阿米亚 ${Number(s.group || 0) + 1}区 · ${Number(s.index || idx + 1)}服`
        : `服务器 ${s.id ?? idx + 1}`;
  return {
    ...s,
    id: s.id ?? idx,
    name: label,
    host: typeof s.host === "string" ? s.host : "",
  };
}

function normalizeCharSlot(c, idx) {
  if (!c || typeof c !== "object") return { slot: idx, name: "", level: 0, classId: 0, classMaster: 2 };
  const hasExplicitClass = c.classId !== undefined && c.classId !== null && Number.isFinite(Number(c.classId));
  const classId = hasExplicitClass ? Number(c.classId) : deriveClassIdFromFace(c.face);
  return {
    ...c,
    slot: Number.isFinite(Number(c.slot)) ? Number(c.slot) : idx,
    name: typeof c.name === "string" ? c.name : "",
    level: Number(c.level || 0),
    classId,
    classMaster: Number(c.classMaster || 2),
  };
}

function normalizeItemList(list) {
  return asArray(list)
    .filter((it) => it && typeof it === "object" && Number(it.id || 0) > 0)
    .map((it) => ({
      ...it,
      slot: Number(it.slot || 0),
      id: Number(it.id || 0),
      name: typeof it.name === "string" ? it.name : "",
      level: Number(it.refine ?? it.level ?? 0),
      count: Number(it.amount ?? it.count ?? 1),
    }));
}

function normalizeSkillList(list) {
  return asArray(list).map((sk, idx) => {
    const index = Number.isFinite(Number(sk?.index)) ? Number(sk.index) : idx;
    const mastery =
      sk?.mastery !== undefined && Number.isFinite(Number(sk.mastery))
        ? Number(sk.mastery)
        : Math.max(0, Math.min(2, Math.floor(index / 8)));
    return {
      ...sk,
      index,
      id: Number(sk?.skillId ?? sk?.id ?? 0),
      skillId: Number(sk?.skillId ?? sk?.id ?? 0),
      mastery,
      mp: Number(sk?.mana ?? sk?.mp ?? 0),
      mana: Number(sk?.mana ?? sk?.mp ?? 0),
      cooldown: Number(sk?.delay ?? sk?.cooldown ?? 0),
      learned: Boolean(sk?.learned),
      name: typeof sk?.name === "string" ? sk.name : "",
    };
  });
}

function normalizeMailList(list) {
  return asArray(list)
    .filter((m) => m && typeof m === "object" && Number(m.mailId || 0) > 0)
    .map((m) => ({
      ...m,
      mailId: Number(m.mailId || 0),
      title: typeof m.title === "string" ? m.title : "",
      body: typeof m.body === "string" ? m.body : "",
      read: Boolean(m.read),
      claimed: Boolean(m.claimed),
      hasAttachment: Boolean(m.hasAttachment),
      rewardExp: Number(m.rewardExp || 0),
      rewardGold: Number(m.rewardGold || 0),
      rewardItemId: Number(m.rewardItemId || 0),
      rewardItemQty: Number(m.rewardItemQty || 0),
    }));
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
  const ml = asObject(raw.mail);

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
      servers: asArray(st.servers).map(normalizeServer),
      charSlots: asArray(st.charSlots).map(normalizeCharSlot),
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
      equip: normalizeItemList(inv.equip),
      carry: normalizeItemList(inv.carry),
    },
    skills: {
      ...base.skills,
      ...sk,
      masteries: Array.isArray(sk.masteries) && sk.masteries.length === 3 ? sk.masteries : [0, 0, 0],
      skills: normalizeSkillList(sk.skills),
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
    mail: {
      unreadCount: Number(ml.unreadCount || 0),
      lastStatus: Number(ml.lastStatus || 0),
      mails: normalizeMailList(ml.mails),
    },
  };
}
