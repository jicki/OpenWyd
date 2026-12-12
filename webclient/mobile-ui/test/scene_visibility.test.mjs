import test from "node:test";
import assert from "node:assert/strict";

import {
  FIELD_SCENE_TYPE,
  isFieldHudVisibleForScene,
  mountMobileHud,
} from "../index.mjs";

function makeFakeElement(tag) {
  const attrs = new Map();
  const classes = new Set();
  const listeners = new Map();
  const children = [];
  return {
    tagName: tag.toUpperCase(),
    id: "",
    className: "",
    textContent: "",
    style: {},
    children,
    setAttribute(k, v) {
      attrs.set(k, String(v));
    },
    getAttribute(k) {
      return attrs.has(k) ? attrs.get(k) : null;
    },
    classList: {
      add(c) {
        classes.add(c);
      },
      remove(c) {
        classes.delete(c);
      },
      toggle(c, force) {
        if (force === undefined) {
          if (classes.has(c)) {
            classes.delete(c);
            return false;
          }
          classes.add(c);
          return true;
        }
        if (force) classes.add(c);
        else classes.delete(c);
        return Boolean(force);
      },
      contains(c) {
        return classes.has(c);
      },
    },
    addEventListener(type, fn) {
      if (!listeners.has(type)) listeners.set(type, []);
      listeners.get(type).push(fn);
    },
    appendChild(child) {
      children.push(child);
      return child;
    },
    remove() {},
    getBoundingClientRect() {
      return { left: 0, top: 0, width: 132, height: 132 };
    },
  };
}

function makeFakeDocument() {
  const byId = new Map();
  const head = makeFakeElement("head");
  const body = makeFakeElement("body");
  const trackAppend = (parent) => {
    const orig = parent.appendChild.bind(parent);
    parent.appendChild = (el) => {
      if (el.id) byId.set(el.id, el);
      return orig(el);
    };
  };
  trackAppend(head);
  trackAppend(body);
  return {
    head,
    body,
    createElement: (tag) => makeFakeElement(tag),
    getElementById: (id) => byId.get(id) || null,
  };
}

test("isFieldHudVisibleForScene shows HUD only in Field (30000) or when sceneType is unknown", () => {
  assert.equal(FIELD_SCENE_TYPE, 30000);
  assert.equal(isFieldHudVisibleForScene(30000), true);
  assert.equal(isFieldHudVisibleForScene(30001), false); // SelectChar
  assert.equal(isFieldHudVisibleForScene(30002), false); // SelectServer
  assert.equal(isFieldHudVisibleForScene(0), false);
  assert.equal(isFieldHudVisibleForScene(null), true);
  assert.equal(isFieldHudVisibleForScene(undefined), true);
});

test("mountMobileHud auto-hides off-field and shows on entering Field (30000)", () => {
  let currentScene = 30002; // SelectServer
  const fakeDoc = makeFakeDocument();
  const fakeModule = {
    _wyd_get_scene_type: () => currentScene,
  };

  const api = mountMobileHud({
    rootDocument: fakeDoc,
    getModule: () => fakeModule,
    pollIntervalMs: 0,
  });
  assert.ok(api);
  assert.equal(api.hud.classList.contains("is-hidden-off-field"), true);
  assert.equal(api.hud.getAttribute("data-scene-visible"), "0");

  // SelectChar (30001) -> still hidden so Criar/Voltar are unobstructed
  currentScene = 30001;
  assert.equal(api.syncSceneVisibility(), false);
  assert.equal(api.hud.classList.contains("is-hidden-off-field"), true);

  // Field (30000) -> visible
  currentScene = 30000;
  assert.equal(api.syncSceneVisibility(), true);
  assert.equal(api.hud.classList.contains("is-hidden-off-field"), false);
  assert.equal(api.hud.getAttribute("data-scene-visible"), "1");

  api.unmount();
});

test("mountMobileHud stays visible when WASM module is absent (unit test compatibility)", () => {
  const fakeDoc = makeFakeDocument();
  const api = mountMobileHud({
    rootDocument: fakeDoc,
    getModule: () => null,
    pollIntervalMs: 0,
  });
  assert.ok(api);
  assert.equal(api.hud.classList.contains("is-hidden-off-field"), false);
  assert.equal(api.hud.getAttribute("data-scene-visible"), "1");
  api.unmount();
});
