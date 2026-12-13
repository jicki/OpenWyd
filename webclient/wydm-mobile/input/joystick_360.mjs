export function createJoystick360({ container, onVector, deadzone = 0.12 } = {}) {
  if (!container) {
    return { reset() {}, dispose() {} };
  }

  const doc = container.ownerDocument;
  const baseEl = doc.createElement("div");
  baseEl.className = "wydm-joy-base";
  const ringEl = doc.createElement("div");
  ringEl.className = "wydm-joy-ring";
  const knobEl = doc.createElement("div");
  knobEl.className = "wydm-joy-knob";
  baseEl.appendChild(ringEl);
  baseEl.appendChild(knobEl);
  container.appendChild(baseEl);

  let activePointerId = null;
  let centerX = 0;
  let centerY = 0;
  let radius = 48;

  function emit(dx, dy) {
    if (typeof onVector === "function") {
      onVector(dx, dy);
    }
  }

  function updateKnob(px, py) {
    knobEl.style.transform = `translate(${px.toFixed(1)}px, ${py.toFixed(1)}px)`;
  }

  function handlePoint(clientX, clientY) {
    const rawX = clientX - centerX;
    const rawY = clientY - centerY;
    const dist = Math.hypot(rawX, rawY);
    const normDist = radius > 0 ? dist / radius : 0;

    if (normDist < deadzone || dist < 1e-4) {
      updateKnob(0, 0);
      emit(0, 0);
      return;
    }

    const clamped = Math.min(dist, radius);
    const ux = rawX / dist;
    const uy = rawY / dist;
    updateKnob(ux * clamped, uy * clamped);

    // Screen up (clientY < centerY) maps to +Y forward in camera-relative world coordinates.
    emit(ux, -uy);
  }

  function onPointerDown(ev) {
    if (activePointerId !== null) return;
    ev.stopPropagation?.();
    ev.preventDefault?.();
    activePointerId = ev.pointerId ?? 0;
    const rect = container.getBoundingClientRect ? container.getBoundingClientRect() : { left: 0, top: 0, width: 120, height: 120 };
    centerX = rect.left + rect.width / 2;
    centerY = rect.top + rect.height / 2;
    radius = Math.max(24, Math.min(rect.width, rect.height) * 0.42);
    container.setPointerCapture?.(activePointerId);
    container.classList?.add("is-active");
    handlePoint(ev.clientX ?? centerX, ev.clientY ?? centerY);
  }

  function onPointerMove(ev) {
    if (activePointerId === null || (ev.pointerId ?? 0) !== activePointerId) return;
    ev.stopPropagation?.();
    ev.preventDefault?.();
    handlePoint(ev.clientX ?? centerX, ev.clientY ?? centerY);
  }

  function release(ev) {
    if (activePointerId === null) return;
    if (ev && ev.pointerId !== undefined && ev.pointerId !== activePointerId) return;
    ev?.stopPropagation?.();
    container.releasePointerCapture?.(activePointerId);
    activePointerId = null;
    container.classList?.remove("is-active");
    updateKnob(0, 0);
    emit(0, 0);
  }

  container.addEventListener("pointerdown", onPointerDown);
  container.addEventListener("pointermove", onPointerMove);
  container.addEventListener("pointerup", release);
  container.addEventListener("pointercancel", release);

  return {
    reset() {
      release(null);
    },
    dispose() {
      release(null);
      container.removeEventListener("pointerdown", onPointerDown);
      container.removeEventListener("pointermove", onPointerMove);
      container.removeEventListener("pointerup", release);
      container.removeEventListener("pointercancel", release);
      baseEl.remove();
    },
  };
}
