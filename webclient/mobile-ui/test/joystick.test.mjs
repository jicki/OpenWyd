import test from "node:test";
import assert from "node:assert/strict";

import { createJoystickController } from "../joystick.mjs";

test("joystick filters deadzone, clamps to unit circle, and isolates multi-touch pointers", () => {
  const vectors = [];
  const joy = createJoystickController({
    centerX: 100,
    centerY: 100,
    maxRadius: 60,
    deadzone: 0.15,
    onChange: (vec) => vectors.push({ ...vec }),
  });

  // Pointer 1 starts at center.
  assert.equal(joy.handlePointerDown(1, 100, 100), true);
  // Movement within deadzone (< 0.15 * 60 = 9px) yields (0, 0).
  const vDead = joy.handlePointerMove(1, 105, 103);
  assert.deepEqual(vDead, { dx: 0, dy: 0, magnitude: 0 });

  // Movement far outside maxRadius clamps cleanly onto unit circle.
  const vFar = joy.handlePointerMove(1, 300, 100);
  assert.ok(Math.hypot(vFar.dx, vFar.dy) <= 1.000001);
  assert.ok(vFar.dx > 0.99 && Math.abs(vFar.dy) < 0.01);

  // Second finger (pointerId=2) must NOT interfere with active joystick pointer 1.
  assert.equal(joy.handlePointerDown(2, 50, 50), false);
  const vIgnored = joy.handlePointerMove(2, 10, 10);
  assert.equal(vIgnored, null);
  assert.equal(joy.getState().activePointerId, 1);
  assert.ok(joy.getState().dx > 0.99);

  // Releasing pointer 2 does not release pointer 1.
  assert.equal(joy.handlePointerUp(2), false);
  assert.equal(joy.getState().activePointerId, 1);

  // Releasing pointer 1 resets joystick to neutral (0, 0).
  assert.equal(joy.handlePointerUp(1), true);
  assert.deepEqual(joy.getState(), {
    activePointerId: null,
    dx: 0,
    dy: 0,
    magnitude: 0,
  });
  assert.ok(vectors.length >= 3);
});
