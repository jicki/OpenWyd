export function createJoystickController({
  centerX = 0,
  centerY = 0,
  maxRadius = 60,
  deadzone = 0.15,
  onChange = null,
} = {}) {
  const safeRadius = Math.max(1, Number(maxRadius) || 60);
  const safeDeadzone = Math.min(0.95, Math.max(0, Number(deadzone) || 0));

  let originX = Number(centerX) || 0;
  let originY = Number(centerY) || 0;
  let activePointerId = null;
  let dx = 0;
  let dy = 0;
  let magnitude = 0;

  function emit() {
    if (typeof onChange === "function") {
      onChange({ dx, dy, magnitude });
    }
  }

  function setCenter(x, y) {
    originX = Number(x) || 0;
    originY = Number(y) || 0;
  }

  function updateVector(clientX, clientY) {
    const rawX = clientX - originX;
    const rawY = clientY - originY;
    const dist = Math.hypot(rawX, rawY);
    const normDist = dist / safeRadius;

    if (normDist < safeDeadzone || dist === 0) {
      dx = 0;
      dy = 0;
      magnitude = 0;
    } else {
      const clampedMag = Math.min(1, normDist);
      dx = (rawX / dist) * clampedMag;
      dy = (rawY / dist) * clampedMag;
      magnitude = clampedMag;
    }
    emit();
    return { dx, dy, magnitude };
  }

  function handlePointerDown(pointerId, clientX, clientY) {
    if (activePointerId !== null) {
      return false;
    }
    activePointerId = pointerId;
    updateVector(clientX, clientY);
    return true;
  }

  function handlePointerMove(pointerId, clientX, clientY) {
    if (activePointerId === null || pointerId !== activePointerId) {
      return null;
    }
    return updateVector(clientX, clientY);
  }

  function handlePointerUp(pointerId) {
    if (activePointerId === null || pointerId !== activePointerId) {
      return false;
    }
    activePointerId = null;
    dx = 0;
    dy = 0;
    magnitude = 0;
    emit();
    return true;
  }

  function getState() {
    return { activePointerId, dx, dy, magnitude };
  }

  return {
    setCenter,
    handlePointerDown,
    handlePointerMove,
    handlePointerUp,
    getState,
  };
}
