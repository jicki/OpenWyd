import test from "node:test";
import assert from "node:assert/strict";

import { createWasmInputBridge } from "../wasm_input_bridge.mjs";

test("wasm_input_bridge switchSkillPreset invokes _wyd_send_skill_preset_sync(1, presetIdx, ...)", () => {
  const calls = [];
  const fakeModule = {
    _wyd_send_skill_preset_sync(action, presetIdx, slotsPtr, slotCount, namePtr) {
      calls.push({ action, presetIdx, slotsPtr, slotCount, namePtr });
      return 1;
    },
  };

  const bridge = createWasmInputBridge(() => fakeModule);
  assert.equal(typeof bridge.switchSkillPreset, "function");
  assert.equal(bridge.switchSkillPreset(0), true);
  assert.equal(bridge.switchSkillPreset(1), true);
  assert.equal(bridge.switchSkillPreset(2), true);

  assert.deepEqual(calls, [
    { action: 1, presetIdx: 0, slotsPtr: 0, slotCount: 0, namePtr: 0 },
    { action: 1, presetIdx: 1, slotsPtr: 0, slotCount: 0, namePtr: 0 },
    { action: 1, presetIdx: 2, slotsPtr: 0, slotCount: 0, namePtr: 0 },
  ]);
});

test("wasm_input_bridge switchSkillPreset rejects invalid preset index and handles missing module export", () => {
  const calls = [];
  const bridge = createWasmInputBridge(() => ({
    _wyd_send_skill_preset_sync(...args) {
      calls.push(args);
      return 1;
    },
  }));

  assert.equal(bridge.switchSkillPreset(-1), false);
  assert.equal(bridge.switchSkillPreset(3), false);
  assert.equal(bridge.switchSkillPreset(1.5), false);
  assert.equal(calls.length, 0);

  const missingExportBridge = createWasmInputBridge(() => ({}));
  assert.equal(missingExportBridge.switchSkillPreset(1), false);

  const nullModuleBridge = createWasmInputBridge(() => null);
  assert.equal(nullModuleBridge.switchSkillPreset(1), false);
});
