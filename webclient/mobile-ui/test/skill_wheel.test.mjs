import test from "node:test";
import assert from "node:assert/strict";

import { createSkillWheelController } from "../skill_wheel.mjs";

test("skill wheel switches presets 0->1->2 and blocks casts while on cooldown", () => {
  let nowMs = 1000;
  const presetSwitches = [];
  const casts = [];

  const wheel = createSkillWheelController({
    now: () => nowMs,
    presets: [
      { name: "Farm", slots: [1, 2, 3, 4, 5, 6], transcendenceSkillId: 304 },
      { name: "PvP", slots: [11, 12, 13, 14, 15, 16], transcendenceSkillId: 304 },
      { name: "Boss", slots: [21, 22, 23, 24, 25, 26], transcendenceSkillId: 304 },
    ],
    onPresetSwitch: (idx, preset) => presetSwitches.push({ idx, name: preset.name }),
    onCast: (evt) => casts.push(evt),
  });

  assert.equal(wheel.getActivePresetIndex(), 0);
  assert.deepEqual(wheel.getActiveSlots(), [1, 2, 3, 4, 5, 6]);

  // Cast slot 0 -> succeeds and puts skill 1 on 3000ms cooldown.
  assert.equal(wheel.triggerSlot(0, 3000), true);
  assert.equal(casts.length, 1);
  assert.equal(casts[0].skillId, 1);

  // Immediate re-cast while on cooldown is rejected.
  assert.equal(wheel.triggerSlot(0, 3000), false);
  assert.equal(casts.length, 1);

  // Cast Transcendence skill (304) with 11000ms cooldown.
  assert.equal(wheel.triggerTranscendence(11000), true);
  assert.equal(casts.length, 2);
  assert.equal(casts[1].skillId, 304);
  assert.equal(casts[1].isTranscendence, true);

  // Switch presets 0 -> 1 -> 2.
  assert.equal(wheel.switchPreset(1), true);
  assert.equal(wheel.getActivePresetIndex(), 1);
  assert.deepEqual(wheel.getActiveSlots(), [11, 12, 13, 14, 15, 16]);

  // Transcendence cooldown MUST survive preset switch (Phase 04 invariant).
  assert.equal(wheel.triggerTranscendence(11000), false);

  assert.equal(wheel.switchPreset(2), true);
  assert.equal(wheel.getActivePresetIndex(), 2);
  assert.deepEqual(wheel.getActiveSlots(), [21, 22, 23, 24, 25, 26]);
  assert.equal(wheel.switchPreset(3), false);

  assert.deepEqual(presetSwitches, [
    { idx: 1, name: "PvP" },
    { idx: 2, name: "Boss" },
  ]);

  // After cooldown expires, transcendence cast is allowed again.
  nowMs = 12000;
  assert.equal(wheel.triggerTranscendence(11000), true);
  assert.equal(casts.length, 3);
});
