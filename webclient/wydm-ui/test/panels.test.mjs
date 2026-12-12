import test from "node:test";
import assert from "node:assert/strict";

import { DICTIONARIES, SUPPORTED_LOCALES, normalizeLocale, t } from "../i18n.mjs";
import { getEnhancePitySummary, createEnhancePanel } from "../enhance_panel.mjs";
import { validateTransferPairing, createTransferPanel } from "../transfer_panel.mjs";
import { createPresetEditor } from "../preset_editor.mjs";
import { evaluateTierClaimState, createSeasonPassPanel } from "../season_pass_panel.mjs";
import { clampAutoHuntConfig, createArenaAutoHuntPanel } from "../arena_autohunt_panel.mjs";
import {
  validateRegisterInput,
  validateChangePasswordInput,
  createAuthPanel,
} from "../auth_panel.mjs";
import { mountWydMPanels } from "../panel_host.mjs";

function createFakeClassList(el) {
  const set = new Set();
  const sync = () => {
    el._className = Array.from(set).join(" ");
  };
  return {
    add(...names) {
      for (const n of names) if (n) set.add(n);
      sync();
    },
    remove(...names) {
      for (const n of names) set.delete(n);
      sync();
    },
    toggle(name, force) {
      if (force === undefined) {
        if (set.has(name)) set.delete(name);
        else set.add(name);
      } else if (force) {
        set.add(name);
      } else {
        set.delete(name);
      }
      sync();
      return set.has(name);
    },
    contains(name) {
      return set.has(name);
    },
    _resetFromString(str) {
      set.clear();
      for (const part of String(str || "").split(/\s+/)) {
        if (part) set.add(part);
      }
      sync();
    },
  };
}

function createFakeElement(tagName, ownerDocument) {
  const listeners = new Map();
  const attrs = new Map();
  const el = {
    tagName: String(tagName).toUpperCase(),
    ownerDocument,
    id: "",
    type: "",
    name: "",
    value: "",
    checked: false,
    disabled: false,
    min: "",
    max: "",
    step: "",
    maxLength: 0,
    placeholder: "",
    rel: "",
    href: "",
    _textContent: "",
    _className: "",
    style: {},
    dataset: {},
    children: [],
    parentNode: null,
    classList: null,
    get className() {
      return this._className;
    },
    set className(val) {
      this.classList._resetFromString(val);
    },
    get textContent() {
      if (this.children.length === 0) return this._textContent;
      return this.children.map((c) => c.textContent).join("");
    },
    set textContent(val) {
      this._textContent = String(val ?? "");
      this.children = [];
    },
    get innerHTML() {
      return this._textContent;
    },
    set innerHTML(val) {
      this._textContent = String(val ?? "");
      this.children = [];
    },
    appendChild(child) {
      if (child.parentNode) {
        const idx = child.parentNode.children.indexOf(child);
        if (idx >= 0) child.parentNode.children.splice(idx, 1);
      }
      child.parentNode = this;
      this.children.push(child);
      return child;
    },
    removeChild(child) {
      const idx = this.children.indexOf(child);
      if (idx >= 0) {
        this.children.splice(idx, 1);
        child.parentNode = null;
      }
      return child;
    },
    remove() {
      if (this.parentNode) this.parentNode.removeChild(this);
    },
    setAttribute(k, v) {
      const sv = String(v);
      attrs.set(k, sv);
      if (k === "id") this.id = sv;
      if (k === "class") this.className = sv;
      if (k === "disabled") this.disabled = true;
    },
    removeAttribute(k) {
      attrs.delete(k);
      if (k === "disabled") this.disabled = false;
    },
    getAttribute(k) {
      if (k === "id" && this.id) return this.id;
      return attrs.has(k) ? attrs.get(k) : null;
    },
    addEventListener(type, fn) {
      if (!listeners.has(type)) listeners.set(type, []);
      listeners.get(type).push(fn);
    },
    removeEventListener(type, fn) {
      const list = listeners.get(type);
      if (!list) return;
      const idx = list.indexOf(fn);
      if (idx >= 0) list.splice(idx, 1);
    },
    focus() {
      ownerDocument.activeElement = this;
    },
    blur() {
      if (ownerDocument.activeElement === this) {
        ownerDocument.activeElement = ownerDocument.body;
      }
    },
    dispatchEvent(event) {
      const ev = {
        type: event.type,
        target: event.target || this,
        currentTarget: this,
        key: event.key || "",
        data: event.data || "",
        isComposing: Boolean(event.isComposing),
        bubbles: event.bubbles !== false,
        defaultPrevented: false,
        propagationStopped: false,
        preventDefault() {
          this.defaultPrevented = true;
        },
        stopPropagation() {
          this.propagationStopped = true;
        },
      };
      let node = this;
      while (node) {
        ev.currentTarget = node;
        const list = node._listeners.get(ev.type) || [];
        for (const fn of [...list]) {
          fn(ev);
        }
        if (ev.propagationStopped || !ev.bubbles) break;
        node = node.parentNode;
      }
      return ev;
    },
    click() {
      if (this.disabled) return;
      return this.dispatchEvent({ type: "click", bubbles: true });
    },
    querySelector(selector) {
      return this.querySelectorAll(selector)[0] || null;
    },
    querySelectorAll(selector) {
      const matches = [];
      const testAttr = selector.match(/^\[([^=\]]+)="([^"]*)"\]$/);
      const testClass = selector.startsWith(".") ? selector.slice(1) : null;
      const testId = selector.startsWith("#") ? selector.slice(1) : null;
      const walk = (node) => {
        for (const child of node.children) {
          let ok = false;
          if (testAttr) {
            ok = child.getAttribute(testAttr[1]) === testAttr[2];
          } else if (testClass) {
            ok = child.classList.contains(testClass);
          } else if (testId) {
            ok = child.id === testId;
          } else {
            ok = child.tagName === selector.toUpperCase();
          }
          if (ok) matches.push(child);
          walk(child);
        }
      };
      walk(this);
      return matches;
    },
    contains(target) {
      let cur = target;
      while (cur) {
        if (cur === this) return true;
        cur = cur.parentNode;
      }
      return false;
    },
    _listeners: listeners,
  };
  el.classList = createFakeClassList(el);
  return el;
}

function createFakeDocument() {
  const docListeners = new Map();
  const doc = {
    head: null,
    body: null,
    documentElement: null,
    activeElement: null,
    addEventListener(type, fn) {
      if (!docListeners.has(type)) docListeners.set(type, []);
      docListeners.get(type).push(fn);
    },
    removeEventListener(type, fn) {
      const list = docListeners.get(type);
      if (!list) return;
      const idx = list.indexOf(fn);
      if (idx >= 0) list.splice(idx, 1);
    },
    dispatchEvent(event) {
      const ev = {
        type: event.type,
        target: event.target || doc,
        currentTarget: doc,
        key: event.key || "",
        data: event.data || "",
        isComposing: Boolean(event.isComposing),
        bubbles: event.bubbles !== false,
        defaultPrevented: false,
        propagationStopped: false,
        preventDefault() {
          this.defaultPrevented = true;
        },
        stopPropagation() {
          this.propagationStopped = true;
        },
      };
      const list = docListeners.get(ev.type) || [];
      for (const fn of [...list]) fn(ev);
      return ev;
    },
    createElement(tag) {
      return createFakeElement(tag, doc);
    },
    getElementById(id) {
      const roots = [doc.head, doc.body].filter(Boolean);
      const search = (node) => {
        if (node.id === id) return node;
        for (const child of node.children) {
          const found = search(child);
          if (found) return found;
        }
        return null;
      };
      for (const r of roots) {
        const hit = search(r);
        if (hit) return hit;
      }
      return null;
    },
    querySelector(sel) {
      return doc.body.querySelector(sel);
    },
    querySelectorAll(sel) {
      return doc.body.querySelectorAll(sel);
    },
  };
  doc.documentElement = createFakeElement("html", doc);
  doc.head = createFakeElement("head", doc);
  doc.body = createFakeElement("body", doc);
  doc.documentElement.appendChild(doc.head);
  doc.documentElement.appendChild(doc.body);
  doc.activeElement = doc.body;
  return doc;
}

test("i18n: all 3 locales (en, zh, pt) have identical non-empty key sets and interpolate params", () => {
  assert.deepEqual(SUPPORTED_LOCALES, ["en", "zh", "pt"]);
  assert.equal(normalizeLocale("zh-CN"), "zh");
  assert.equal(normalizeLocale("pt-BR"), "pt");
  assert.equal(normalizeLocale("en-US"), "en");
  assert.equal(normalizeLocale("unknown"), "en");

  const enKeys = Object.keys(DICTIONARIES.en).sort();
  assert.ok(enKeys.length >= 40, `Expected rich dictionary, got ${enKeys.length} keys`);

  for (const locale of SUPPORTED_LOCALES) {
    const dict = DICTIONARIES[locale];
    const keys = Object.keys(dict).sort();
    assert.deepEqual(keys, enKeys, `Locale '${locale}' keys must match 'en' exactly`);
    for (const key of keys) {
      assert.equal(typeof dict[key], "string", `${locale}.${key} must be a string`);
      assert.ok(dict[key].trim().length > 0, `${locale}.${key} must be non-empty`);
    }
  }

  const sample = t("zh", "enhance.pityCounter", { current: 3, max: 4 });
  assert.ok(sample.includes("3") && sample.includes("4"));
});

test("enhance_panel: pity progress calculation and _wyd_send_equip_enhance_v2 dispatch", () => {
  const safe = getEnhancePitySummary({ currentLevel: 3, pityCount: 0 });
  assert.equal(safe.isSafeZone, true);
  assert.equal(safe.canBreak, false);
  assert.equal(safe.baseRatePercent, 100);
  assert.equal(safe.pityMax, 1);

  const mid = getEnhancePitySummary({ currentLevel: 8, pityCount: 2 });
  assert.equal(mid.isSafeZone, false);
  assert.equal(mid.canBreak, false);
  assert.equal(mid.pityMax, 4);
  assert.equal(mid.pityPercent, 50);
  assert.equal(mid.guaranteedNext, false);

  const notYetGuaranteed = getEnhancePitySummary({ currentLevel: 12, pityCount: 9 });
  assert.equal(notYetGuaranteed.canBreak, true);
  assert.equal(notYetGuaranteed.pityMax, 10);
  assert.equal(notYetGuaranteed.guaranteedNext, false);
  assert.equal(notYetGuaranteed.effectiveRatePercent, 18);

  const guaranteed = getEnhancePitySummary({ currentLevel: 12, pityCount: 10 });
  assert.equal(guaranteed.canBreak, true);
  assert.equal(guaranteed.pityMax, 10);
  assert.equal(guaranteed.guaranteedNext, true);
  assert.equal(guaranteed.effectiveRatePercent, 100);

  const calls = [];
  const doc = createFakeDocument();
  const fakeModule = {
    _wyd_send_equip_enhance_v2(slot, useProtection, key) {
      calls.push({ slot, useProtection, key });
      return 1;
    },
  };

  const panel = createEnhancePanel({
    doc,
    getModule: () => fakeModule,
    getLocale: () => "en",
  });
  panel.setState({ carrySlot: 5, currentLevel: 8, pityCount: 3, useProtection: true });
  const bar = panel.element.querySelector('[data-testid="enhance-pity-fill"]');
  assert.ok(bar, "pity progress bar element must exist");
  assert.equal(bar.style.width, "75%");

  const ok = panel.submitEnhance();
  assert.equal(ok, true);
  assert.equal(calls.length, 1);
  assert.equal(calls[0].slot, 5);
  assert.equal(calls[0].useProtection, 1);
  assert.ok(typeof calls[0].key === "string" && calls[0].key.length > 0);
});

test("transfer_panel: cross-slot / aliased-slot guard disables confirm button and blocks dispatch", () => {
  assert.equal(
    validateTransferPairing({
      sourceSlot: 0,
      sourcePart: "weapon",
      targetSlot: 1,
      targetPart: "armor",
      materialSlot: 2,
      sourceGrade: 2,
      targetGrade: 2,
    }).valid,
    false
  );
  assert.equal(
    validateTransferPairing({
      sourceSlot: 0,
      sourcePart: "weapon",
      targetSlot: 1,
      targetPart: "armor",
      materialSlot: 2,
      sourceGrade: 2,
      targetGrade: 2,
    }).reason,
    "cross_part"
  );
  assert.equal(
    validateTransferPairing({
      sourceSlot: 4,
      sourcePart: "weapon",
      targetSlot: 4,
      targetPart: "weapon",
      materialSlot: 2,
      sourceGrade: 2,
      targetGrade: 2,
    }).reason,
    "same_slot"
  );
  assert.equal(
    validateTransferPairing({
      sourceSlot: 0,
      sourcePart: "weapon",
      targetSlot: 1,
      targetPart: "weapon",
      materialSlot: 2,
      sourceGrade: 3,
      targetGrade: 2,
    }).reason,
    "grade_too_low"
  );

  const calls = [];
  const doc = createFakeDocument();
  const fakeModule = {
    _wyd_send_equip_transfer(src, dst, mat, key) {
      calls.push({ src, dst, mat, key });
      return 1;
    },
  };

  const panel = createTransferPanel({
    doc,
    getModule: () => fakeModule,
    getLocale: () => "en",
  });

  // Invalid cross-part pairing disables confirm button and blocks send
  panel.setState({
    sourceSlot: 0,
    sourcePart: "weapon",
    targetSlot: 1,
    targetPart: "boots",
    materialSlot: 2,
    sourceGrade: 2,
    targetGrade: 3,
  });
  const confirmBtn = panel.element.querySelector('[data-testid="transfer-confirm-btn"]');
  assert.equal(confirmBtn.disabled, true);
  assert.equal(panel.submitTransfer(), false);
  assert.equal(calls.length, 0);

  // Valid same-part pairing enables confirm button and sends packet
  panel.setState({ targetPart: "weapon" });
  assert.equal(confirmBtn.disabled, false);
  assert.equal(panel.submitTransfer(), true);
  assert.equal(calls.length, 1);
  assert.equal(calls[0].src, 0);
  assert.equal(calls[0].dst, 1);
  assert.equal(calls[0].mat, 2);
});

test("preset_editor: edits 3 presets x 10 slots and dispatches save (action=0) and switch (action=1)", () => {
  const calls = [];
  const doc = createFakeDocument();
  const fakeModule = {
    _wyd_send_skill_preset_sync(action, presetIdx, slots, slotCount, name) {
      calls.push({ action, presetIdx, slots, slotCount, name });
      return 1;
    },
  };

  const panel = createPresetEditor({
    doc,
    getModule: () => fakeModule,
    getLocale: () => "pt",
  });

  panel.setActivePreset(1);
  panel.setPresetName("Arena Burst");
  panel.setSlotSkill(0, 12);
  panel.setSlotSkill(9, 44);

  assert.equal(panel.saveActivePreset(), true);
  assert.equal(panel.switchActivePreset(1), true);

  assert.equal(calls.length, 2);
  assert.equal(calls[0].action, 0);
  assert.equal(calls[0].presetIdx, 1);
  assert.equal(calls[0].slotCount, 10);
  assert.equal(calls[0].name, "Arena Burst");
  assert.equal(calls[0].slots[0], 12);
  assert.equal(calls[0].slots[9], 44);

  assert.deepEqual(calls[1], {
    action: 1,
    presetIdx: 1,
    slots: 0,
    slotCount: 0,
    name: 0,
  });
});

test("season_pass_panel: disables locked, premium-not-owned, and already-claimed tiers; claims eligible ones", () => {
  const progress = {
    received: true,
    seasonId: 2,
    points: 350,
    tier: 3,
    premiumUnlocked: false,
    freeClaimedBitmap: 1n, // Tier 1 free already claimed (bit 0)
    premiumClaimedBitmap: 0n,
  };

  assert.equal(evaluateTierClaimState(progress, 1, false).status, "claimed");
  assert.equal(evaluateTierClaimState(progress, 1, false).disabled, true);
  assert.equal(evaluateTierClaimState(progress, 2, false).status, "claimable");
  assert.equal(evaluateTierClaimState(progress, 2, false).disabled, false);
  assert.equal(evaluateTierClaimState(progress, 4, false).status, "locked");
  assert.equal(evaluateTierClaimState(progress, 4, false).disabled, true);
  assert.equal(evaluateTierClaimState(progress, 2, true).status, "premium_locked");
  assert.equal(evaluateTierClaimState(progress, 2, true).disabled, true);

  const reqCalls = [];
  const claimCalls = [];
  let serverJson = JSON.stringify({
    received: true,
    rxCount: 1,
    seasonId: 2,
    points: 350,
    tier: 3,
    premiumUnlocked: false,
    freeClaimedBitmap: "1",
    premiumClaimedBitmap: "0",
  });
  const doc = createFakeDocument();
  const fakeModule = {
    _wyd_send_season_progress_req() {
      reqCalls.push(1);
      return 1;
    },
    _wyd_get_season_progress_json() {
      return serverJson;
    },
    _wyd_send_season_claim(seasonId, tier, premiumTrack) {
      claimCalls.push({ seasonId, tier, premiumTrack });
      return 1;
    },
  };

  const panel = createSeasonPassPanel({
    doc,
    getModule: () => fakeModule,
    getLocale: () => "en",
  });

  panel.requestProgress();
  assert.equal(reqCalls.length, 1);

  const freeTier1 = panel.element.querySelector('[data-testid="season-claim-free-1"]');
  const freeTier2 = panel.element.querySelector('[data-testid="season-claim-free-2"]');
  const freeTier4 = panel.element.querySelector('[data-testid="season-claim-free-4"]');
  const premTier2 = panel.element.querySelector('[data-testid="season-claim-premium-2"]');

  assert.equal(freeTier1.disabled, true, "already claimed free tier 1 must be disabled");
  assert.equal(freeTier2.disabled, false, "unclaimed unlocked free tier 2 must be enabled");
  assert.equal(freeTier4.disabled, true, "locked free tier 4 must be disabled");
  assert.equal(premTier2.disabled, true, "premium tier 2 must be disabled when premiumUnlocked=false");

  // Attempting to claim locked/premium fails silently without sending packet
  assert.equal(panel.claimTier(2, true), false);
  assert.equal(panel.claimTier(4, false), false);
  assert.equal(claimCalls.length, 0);

  // Claiming eligible free tier 2 succeeds
  assert.equal(panel.claimTier(2, false), true);
  assert.deepEqual(claimCalls, [{ seasonId: 2, tier: 2, premiumTrack: 0 }]);

  // Unlock premium on server and refresh -> premium tier 2 becomes enabled
  serverJson = JSON.stringify({
    received: true,
    rxCount: 2,
    seasonId: 2,
    points: 350,
    tier: 3,
    premiumUnlocked: true,
    freeClaimedBitmap: "3",
    premiumClaimedBitmap: "0",
  });
  panel.refresh();
  const premTier2After = panel.element.querySelector('[data-testid="season-claim-premium-2"]');
  assert.equal(premTier2After.disabled, false);
  assert.equal(panel.claimTier(2, true), true);
  assert.deepEqual(claimCalls[1], { seasonId: 2, tier: 2, premiumTrack: 1 });
});

test("arena_autohunt_panel: Royal Arena queue, Auto-Hunt clamping/dispatch, and quick-drawer keys", () => {
  const clamped = clampAutoHuntConfig({
    enabled: true,
    hpThresholdPct: 120,
    mpThresholdPct: -10,
    searchRadius: 99,
    attackIntervalMs: 100,
    potionCooldownMs: 250,
    autoUseSkill: 1,
  });
  assert.deepEqual(clamped, {
    enabled: 1,
    hpThresholdPct: 95,
    mpThresholdPct: 0,
    searchRadius: 12,
    attackIntervalMs: 600,
    potionCooldownMs: 1000,
    autoUseSkill: 1,
  });

  const arenaCalls = [];
  const huntCalls = [];
  const keyCalls = [];
  const doc = createFakeDocument();
  const fakeModule = {
    _wyd_send_royal_arena_queue(action) {
      arenaCalls.push(action);
      return 1;
    },
    _wyd_get_royal_arena_json() {
      return JSON.stringify({
        received: true,
        state: 1,
        team: 0,
        queueCount: 6,
        winnerTeam: -1,
        teamAScore: 12,
        teamBScore: 9,
        mvpPlayerId: 0,
        matchId: 77,
      });
    },
    _wyd_send_autohunt_config(enabled, hp, mp, radius, interval, potCd, autoSkill) {
      huntCalls.push({ enabled, hp, mp, radius, interval, potCd, autoSkill });
      return 1;
    },
    _wyd_get_autohunt_json() {
      return JSON.stringify({
        received: true,
        enabled: true,
        hpThresholdPct: 65,
        mpThresholdPct: 40,
        searchRadius: 8,
        attackIntervalMs: 750,
        potionCooldownMs: 1500,
        autoUseSkill: 1,
        resultCode: 0,
      });
    },
    _wyd_key_event(msg, vk, repeat) {
      keyCalls.push({ msg, vk, repeat });
    },
  };

  const panel = createArenaAutoHuntPanel({
    doc,
    getModule: () => fakeModule,
    getLocale: () => "zh",
  });

  assert.equal(panel.sendArenaAction(0), true);
  assert.equal(panel.sendArenaAction(1), true);
  assert.deepEqual(arenaCalls, [0, 1]);

  assert.equal(
    panel.saveAutoHuntConfig({
      enabled: true,
      hpThresholdPct: 99,
      mpThresholdPct: 30,
      searchRadius: 0,
      attackIntervalMs: 400,
      potionCooldownMs: 500,
      autoUseSkill: true,
    }),
    true
  );
  assert.deepEqual(huntCalls, [
    { enabled: 1, hp: 95, mp: 30, radius: 1, interval: 600, potCd: 1000, autoSkill: 1 },
  ]);

  assert.equal(panel.triggerQuickShortcut("inventory"), true);
  assert.equal(panel.triggerQuickShortcut("character"), true);
  assert.equal(panel.triggerQuickShortcut("guild"), true);
  assert.deepEqual(
    keyCalls.filter((k) => k.msg === 0x0100).map((k) => k.vk),
    [0x49, 0x43, 0x47]
  );
});

test("panel_host: mountWydMPanels switches locales, toggles panels, and strictly stops event propagation", () => {
  const doc = createFakeDocument();
  let bodyEventCount = 0;
  for (const type of [
    "mousedown",
    "mouseup",
    "mousemove",
    "pointerdown",
    "pointerup",
    "click",
    "wheel",
    "touchstart",
    "keydown",
    "keyup",
  ]) {
    doc.body.addEventListener(type, () => {
      bodyEventCount += 1;
    });
  }

  const host = mountWydMPanels({
    rootDocument: doc,
    getModule: () => ({}),
    locale: "en",
  });
  assert.ok(host, "mountWydMPanels must return controller API");
  assert.equal(host.getLocale(), "en");
  assert.equal(host.getActivePanel(), null);

  // Open enhance panel and verify all pointer/mouse/keyboard events inside modal do NOT bubble to body
  host.openPanel("enhance");
  assert.equal(host.getActivePanel(), "enhance");

  const modalCard = host.modal;
  for (const type of [
    "mousedown",
    "mouseup",
    "mousemove",
    "pointerdown",
    "pointerup",
    "click",
    "wheel",
    "touchstart",
    "keydown",
    "keyup",
  ]) {
    const ev = modalCard.dispatchEvent({ type, bubbles: true });
    assert.equal(ev.propagationStopped, true, `${type} inside modal must stopPropagation`);
  }
  assert.equal(bodyEventCount, 0, "Zero events inside open panel may leak to document.body / 3D canvas");

  // Dock events also stop propagation
  const dockEv = host.dock.dispatchEvent({ type: "mousedown", bubbles: true });
  assert.equal(dockEv.propagationStopped, true);
  assert.equal(bodyEventCount, 0);

  // Locale switching updates UI cleanly
  host.setLocale("zh");
  assert.equal(host.getLocale(), "zh");
  host.setLocale("pt");
  assert.equal(host.getLocale(), "pt");

  // Close & unmount cleanly
  host.closePanel();
  assert.equal(host.getActivePanel(), null);
  host.unmount();
  assert.equal(doc.getElementById("openwyd-wydm-panels"), null);
});

test("wasm memory marshalling: _malloc/_free/HEAPU8 and UTF8ToString work for real Emscripten module shape", () => {
  const heap = new Uint8Array(4096);
  let nextAlloc = 512;
  const freed = [];
  const sentEnhance = [];
  const sentTransfer = [];
  const sentPreset = [];

  const decoder = new TextDecoder();
  const readCString = (ptr) => {
    let end = ptr;
    while (end < heap.length && heap[end] !== 0) end += 1;
    return decoder.decode(heap.subarray(ptr, end));
  };

  // Preload a JSON response at offset 16
  const seasonJsonBytes = new TextEncoder().encode(
    JSON.stringify({
      received: true,
      seasonId: 5,
      points: 900,
      tier: 6,
      premiumUnlocked: true,
      freeClaimedBitmap: "0",
      premiumClaimedBitmap: "1",
    })
  );
  heap.set(seasonJsonBytes, 16);
  heap[16 + seasonJsonBytes.length] = 0;

  const wasmModule = {
    HEAPU8: heap,
    _malloc(size) {
      const ptr = nextAlloc;
      nextAlloc = (nextAlloc + size + 7) & ~7;
      return ptr;
    },
    _free(ptr) {
      freed.push(ptr);
    },
    UTF8ToString: readCString,
    _wyd_send_equip_enhance_v2(slot, prot, keyPtr) {
      sentEnhance.push({ slot, prot, key: readCString(keyPtr) });
      return 1;
    },
    _wyd_send_equip_transfer(src, dst, mat, keyPtr) {
      sentTransfer.push({ src, dst, mat, key: readCString(keyPtr) });
      return 1;
    },
    _wyd_send_skill_preset_sync(action, idx, slotsPtr, count, namePtr) {
      const view = new DataView(heap.buffer, slotsPtr, count * 2);
      const slots = [];
      for (let i = 0; i < count; i += 1) slots.push(view.getInt16(i * 2, true));
      sentPreset.push({ action, idx, slots, name: readCString(namePtr) });
      return 1;
    },
    _wyd_get_season_progress_json() {
      return 16;
    },
  };

  const doc = createFakeDocument();
  const enhance = createEnhancePanel({ doc, getModule: () => wasmModule, getLocale: () => "en" });
  assert.equal(enhance.submitEnhance(), true);
  assert.equal(sentEnhance.length, 1);
  assert.ok(sentEnhance[0].key.startsWith("enh-0-"));

  const transfer = createTransferPanel({ doc, getModule: () => wasmModule, getLocale: () => "en" });
  assert.equal(transfer.submitTransfer(), true);
  assert.equal(sentTransfer.length, 1);
  assert.ok(sentTransfer[0].key.startsWith("xfer-0-1-"));

  const preset = createPresetEditor({ doc, getModule: () => wasmModule, getLocale: () => "zh" });
  preset.setPresetName("测试配置");
  preset.setSlotSkill(0, 77);
  assert.equal(preset.saveActivePreset(), true);
  assert.equal(sentPreset.length, 1);
  assert.equal(sentPreset[0].name, "测试配置");
  assert.equal(sentPreset[0].slots[0], 77);

  const season = createSeasonPassPanel({ doc, getModule: () => wasmModule, getLocale: () => "en" });
  assert.equal(season.getState().seasonId, 5);
  assert.equal(season.getState().tier, 6);
  assert.equal(season.getState().premiumUnlocked, true);

  // Every allocated buffer was freed
  assert.equal(freed.length, 4);
});

test("panel_host regressions: Escape closes modal, composition events stop propagation, and focus blurs on close/dock clicks", () => {
  const doc = createFakeDocument();
  let bodyCompositionEvents = 0;
  for (const type of ["compositionstart", "compositionupdate", "compositionend"]) {
    doc.body.addEventListener(type, () => {
      bodyCompositionEvents += 1;
    });
  }

  const host = mountWydMPanels({
    rootDocument: doc,
    getModule: () => ({}),
    locale: "en",
  });

  // Clicking non-opening dock toggle blurs focus back to document.body
  const dockToggle = host.dock.querySelector('[data-testid="wydm-dock-toggle"]');
  dockToggle.focus();
  assert.equal(doc.activeElement, dockToggle);
  dockToggle.click();
  assert.equal(doc.activeElement, doc.body, "dock collapse toggle must release focus so game keyboard works");

  // Clicking dock locale while modal closed also blurs focus
  const dockZhBtn = host.dock.querySelector('[data-testid="wydm-locale-zh"]');
  dockZhBtn.focus();
  dockZhBtn.click();
  assert.equal(doc.activeElement, doc.body, "dock locale button must release focus when modal is closed");

  // Opening a panel focuses modal
  host.openPanel("presets");
  assert.equal(host.getActivePanel(), "presets");
  assert.equal(doc.activeElement, host.modal, "openPanel() must focus modal");

  // IME composition events inside modal must NOT bubble to body/window
  for (const type of ["compositionstart", "compositionupdate", "compositionend"]) {
    const ev = host.modal.dispatchEvent({ type, data: "测试", bubbles: true });
    assert.equal(ev.propagationStopped, true, `${type} inside modal must stopPropagation`);
  }
  assert.equal(bodyCompositionEvents, 0, "Zero IME composition events may leak to document.body");

  // Document-level Escape closes the open modal and blurs overlay focus
  const escEv = doc.dispatchEvent({ type: "keydown", key: "Escape", bubbles: true });
  assert.equal(escEv.defaultPrevented, true);
  assert.equal(escEv.propagationStopped, true);
  assert.equal(host.getActivePanel(), null, "Escape must close active modal");
  assert.equal(doc.activeElement, doc.body, "closePanel() must blur focus out of overlay");

  // Re-open and close via active dock button -> focus released
  const dockPresetsBtn = host.dock.querySelector('[data-testid="wydm-dock-presets"]');
  dockPresetsBtn.focus();
  dockPresetsBtn.click();
  assert.equal(host.getActivePanel(), "presets");
  dockPresetsBtn.focus();
  dockPresetsBtn.click();
  assert.equal(host.getActivePanel(), null);
  assert.equal(doc.activeElement, doc.body);

  host.unmount();
});

test("input editing & CJK IME composition: focused inputs are not clobbered mid-edit", () => {
  const doc = createFakeDocument();
  const preset = createPresetEditor({ doc, getModule: () => ({}), getLocale: () => "zh" });
  const nameInput = preset.element.querySelector('[data-testid="preset-name-input"]');

  // Mid-IME composition should not overwrite nameInput.value or commit partial pinyin
  nameInput.focus();
  nameInput.dispatchEvent({ type: "compositionstart", bubbles: true });
  nameInput.value = "ceshi";
  nameInput.dispatchEvent({ type: "input", isComposing: true, bubbles: true });
  assert.equal(nameInput.value, "ceshi");
  assert.equal(preset.getState().presets[0].name, "PvE Farm");

  // compositionend commits and normalizes
  nameInput.value = "测试爆发";
  nameInput.dispatchEvent({ type: "compositionend", data: "测试爆发", bubbles: true });
  assert.equal(preset.getState().presets[0].name, "测试爆发");
  assert.equal(nameInput.value, "测试爆发");

  // Focused numeric slot input allows temporary "-" or "" without clobbering
  const slot0 = preset.element.querySelector('[data-testid="preset-slot-0"]');
  slot0.focus();
  slot0.value = "-";
  slot0.dispatchEvent({ type: "input", bubbles: true });
  assert.equal(slot0.value, "-", "transient '-' while typing -1 must not be overwritten");
  slot0.value = "-1";
  slot0.dispatchEvent({ type: "input", bubbles: true });
  assert.equal(preset.getState().presets[0].slots[0], -1);

  // Enhance focused numeric input allows clearing before typing a new number
  const enhance = createEnhancePanel({ doc, getModule: () => ({}), getLocale: () => "en" });
  const carryInput = enhance.element.querySelector('[data-testid="enhance-slot-input"]');
  carryInput.focus();
  carryInput.value = "";
  carryInput.dispatchEvent({ type: "input", bubbles: true });
  assert.equal(carryInput.value, "", "clearing focused numeric input must not immediately rewrite value");
  carryInput.value = "15";
  carryInput.dispatchEvent({ type: "change", bubbles: true });
  assert.equal(enhance.getState().carrySlot, 15);
});

test("auth_panel: client-side validation enforces username, 8..11 byte password, confirm, and optional 6-digit numeric", () => {
  // Register validation
  assert.equal(
    validateRegisterInput({ username: "ab", password: "Password1", confirmPassword: "Password1" }).reason,
    "invalid_username"
  );
  assert.equal(
    validateRegisterInput({ username: "bad-user!", password: "Password1", confirmPassword: "Password1" }).reason,
    "invalid_username"
  );
  assert.equal(
    validateRegisterInput({ username: "ToolongName13", password: "Password1", confirmPassword: "Password1" }).reason,
    "invalid_username"
  );
  assert.equal(
    validateRegisterInput({ username: "Hero_01", password: "short77", confirmPassword: "short77" }).reason,
    "invalid_password"
  );
  assert.equal(
    validateRegisterInput({ username: "Hero_01", password: "TooLong12345", confirmPassword: "TooLong12345" }).reason,
    "invalid_password"
  );
  assert.equal(
    validateRegisterInput({ username: "Hero_01", password: "        ", confirmPassword: "        " }).reason,
    "invalid_password"
  );
  assert.equal(
    validateRegisterInput({ username: "Hero_01", password: "Password1", confirmPassword: "Password2" }).reason,
    "password_mismatch"
  );
  assert.equal(
    validateRegisterInput({
      username: "Hero_01",
      password: "Password1",
      confirmPassword: "Password1",
      numericPassword: "1234",
    }).reason,
    "invalid_numeric"
  );
  assert.equal(
    validateRegisterInput({
      username: "Hero_01",
      password: "Password1",
      confirmPassword: "Password1",
      numericPassword: "12ab56",
    }).reason,
    "invalid_numeric"
  );
  assert.deepEqual(
    validateRegisterInput({
      username: "Hero_01",
      password: "Password1",
      confirmPassword: "Password1",
      numericPassword: "",
    }),
    { valid: true, reason: null }
  );
  assert.deepEqual(
    validateRegisterInput({
      username: "Hero_01",
      password: "Password123",
      confirmPassword: "Password123",
      numericPassword: "654321",
    }),
    { valid: true, reason: null }
  );

  // Change-password validation
  assert.equal(
    validateChangePasswordInput({ username: "x", oldPassword: "admin", newPassword: "NewPass12" }).reason,
    "invalid_username"
  );
  assert.equal(
    validateChangePasswordInput({ username: "Hero_01", oldPassword: "", newPassword: "NewPass12" }).reason,
    "invalid_old_password"
  );
  assert.equal(
    validateChangePasswordInput({ username: "Hero_01", oldPassword: "OldPass12", newPassword: "short" }).reason,
    "invalid_new_password"
  );
  assert.equal(
    validateChangePasswordInput({ username: "Hero_01", oldPassword: "OldPass12", newPassword: "123456789012" }).reason,
    "invalid_new_password"
  );
  assert.equal(
    validateChangePasswordInput({
      username: "Hero_01",
      oldPassword: "OldPass12",
      newPassword: "NewPass12",
      numericPassword: "999",
    }).reason,
    "invalid_numeric"
  );
  assert.deepEqual(
    validateChangePasswordInput({
      username: "Hero_01",
      oldPassword: "admin",
      newPassword: "NewPass12",
      numericPassword: "123456",
    }),
    { valid: true, reason: null }
  );
});

test("auth_panel: POST /api/auth/register & POST /api/auth/change-password handle 201/409/400/429 and 200/401/400/429", async () => {
  const doc = createFakeDocument();
  const requests = [];
  const responses = [
    { status: 201, body: { status: "created", account_id: 42, username: "Knight_01" } },
    { status: 409, body: { error: "username already exists" } },
    { status: 400, body: { error: "username is reserved" } },
    { status: 429, headers: { "Retry-After": "12" }, body: { error: "rate limit exceeded" } },
    { status: 200, body: { status: "ok", username: "Knight_01" } },
    { status: 401, body: { error: "invalid username or password" } },
    { status: 400, body: { error: "invalid old_password" } },
    { status: 429, headers: { "Retry-After": "5" }, body: { error: "rate limit exceeded" } },
  ];

  const fakeFetch = async (url, init) => {
    requests.push({ url, method: init?.method, headers: init?.headers, body: JSON.parse(init?.body || "{}") });
    const next = responses.shift();
    return {
      ok: next.status >= 200 && next.status < 300,
      status: next.status,
      headers: {
        get(name) {
          const map = next.headers || {};
          for (const [k, v] of Object.entries(map)) {
            if (k.toLowerCase() === String(name).toLowerCase()) return v;
          }
          return null;
        },
      },
      async json() {
        return next.body;
      },
    };
  };

  let locale = "en";
  const panel = createAuthPanel({
    doc,
    getLocale: () => locale,
    fetchFn: fakeFetch,
  });

  // Invalid register input does not call fetch
  panel.setRegisterState({ username: "ab", password: "123", confirmPassword: "456", numericPassword: "" });
  const invalidRes = await panel.submitRegister();
  assert.equal(invalidRes.ok, false);
  assert.equal(requests.length, 0);

  // 1. Register 201 Created (with optional 6-digit secondary password)
  panel.setRegisterState({
    username: "Knight_01",
    password: "InitPass1",
    confirmPassword: "InitPass1",
    numericPassword: "123456",
  });
  const reg201 = await panel.submitRegister();
  assert.equal(reg201.ok, true);
  assert.equal(reg201.status, 201);
  assert.equal(requests.length, 1);
  assert.equal(requests[0].url, "/api/auth/register");
  assert.equal(requests[0].method, "POST");
  assert.deepEqual(requests[0].body, {
    username: "Knight_01",
    password: "InitPass1",
    numeric_password: "123456",
  });
  assert.equal(panel.getState().register.password, "", "passwords must clear after successful register");
  assert.equal(panel.getState().feedbackTone, "ok");

  // 2. Register 409 Conflict (without optional numeric password -> omitted from payload)
  panel.setRegisterState({
    username: "Knight_01",
    password: "InitPass1",
    confirmPassword: "InitPass1",
    numericPassword: "",
  });
  const reg409 = await panel.submitRegister();
  assert.equal(reg409.ok, false);
  assert.equal(reg409.status, 409);
  assert.deepEqual(requests[1].body, {
    username: "Knight_01",
    password: "InitPass1",
  });
  assert.equal(panel.getState().feedbackTone, "error");

  // 3. Register 400 Bad Request
  const reg400 = await panel.submitRegister();
  assert.equal(reg400.ok, false);
  assert.equal(reg400.status, 400);
  assert.ok(panel.getState().feedbackText.includes("reserved"));

  // 4. Register 429 Too Many Requests
  const reg429 = await panel.submitRegister();
  assert.equal(reg429.ok, false);
  assert.equal(reg429.status, 429);
  assert.ok(panel.getState().feedbackText.includes("12"));

  // Switch to Change Password tab
  panel.setMode("change");
  assert.equal(panel.getState().mode, "change");

  // 5. Change Password 200 OK
  panel.setChangeState({
    username: "Knight_01",
    oldPassword: "InitPass1",
    newPassword: "NextPass9",
    numericPassword: "654321",
  });
  const chg200 = await panel.submitChangePassword();
  assert.equal(chg200.ok, true);
  assert.equal(chg200.status, 200);
  assert.equal(requests[4].url, "/api/auth/change-password");
  assert.equal(requests[4].method, "POST");
  assert.deepEqual(requests[4].body, {
    username: "Knight_01",
    old_password: "InitPass1",
    new_password: "NextPass9",
    numeric_password: "654321",
  });
  assert.equal(panel.getState().change.oldPassword, "");
  assert.equal(panel.getState().change.newPassword, "");
  assert.equal(panel.getState().feedbackTone, "ok");

  // 6. Change Password 401 Unauthorized
  panel.setChangeState({
    username: "Knight_01",
    oldPassword: "WrongPass",
    newPassword: "NextPass9",
    numericPassword: "",
  });
  const chg401 = await panel.submitChangePassword();
  assert.equal(chg401.ok, false);
  assert.equal(chg401.status, 401);
  assert.deepEqual(requests[5].body, {
    username: "Knight_01",
    old_password: "WrongPass",
    new_password: "NextPass9",
  });
  assert.equal(panel.getState().feedbackTone, "error");

  // 7. Change Password 400 Bad Request
  const chg400 = await panel.submitChangePassword();
  assert.equal(chg400.ok, false);
  assert.equal(chg400.status, 400);

  // 8. Change Password 429 Too Many Requests in zh locale
  locale = "zh";
  panel.renderLocale();
  const chg429 = await panel.submitChangePassword();
  assert.equal(chg429.ok, false);
  assert.equal(chg429.status, 429);
  assert.ok(panel.getState().feedbackText.includes("5"));
});

test("panel_host: mounts account panel in dock and modal tabs across en/zh/pt", () => {
  const doc = createFakeDocument();
  const host = mountWydMPanels({ rootDocument: doc, getModule: () => ({}), locale: "zh" });
  const dockAccountBtn = host.dock.querySelector('[data-testid="wydm-dock-account"]');
  assert.ok(dockAccountBtn, "dock must include account button");
  assert.equal(dockAccountBtn.textContent, "账号");

  dockAccountBtn.click();
  assert.equal(host.getActivePanel(), "account");
  assert.ok(host.panels.account, "host.panels must expose account controller");

  host.setLocale("en");
  assert.equal(dockAccountBtn.textContent, "Account");
  host.setLocale("pt");
  assert.equal(dockAccountBtn.textContent, "Conta");

  host.unmount();
});

test("panel_host: defaults to zh locale when unset and preserves native input focus on mousedown/pointerdown", () => {
  const doc = createFakeDocument();
  const host = mountWydMPanels({ rootDocument: doc, getModule: () => ({}) });
  assert.equal(host.getLocale(), "zh", "default locale without ?lang/localStorage must be zh");

  host.openPanel("account");
  assert.equal(doc.body.classList.contains("wydm-panel-open"), true);
  assert.equal(doc.activeElement, host.modal);

  const userInput = host.modal.querySelector('[data-testid="auth-reg-username"]');
  assert.ok(userInput, "auth-reg-username input must exist");
  for (const type of ["pointerdown", "mousedown"]) {
    const ev = userInput.dispatchEvent({ type, bubbles: true });
    assert.equal(ev.propagationStopped, true, `${type} inside input must stopPropagation`);
    assert.equal(ev.defaultPrevented, false, `${type} inside input must NOT preventDefault`);
  }
  userInput.focus();
  assert.equal(doc.activeElement, userInput, "input inside account modal must retain focus");

  host.unmount();
});
