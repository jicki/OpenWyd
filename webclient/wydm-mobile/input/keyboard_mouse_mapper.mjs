function isEditableElement(el) {
  if (!el || !el.tagName) return false;
  const tag = String(el.tagName).toUpperCase();
  return tag === "INPUT" || tag === "TEXTAREA" || tag === "SELECT" || Boolean(el.isContentEditable);
}

const MOVE_KEYS = new Map([
  ["KeyW", [0, 1]],
  ["ArrowUp", [0, 1]],
  ["KeyS", [0, -1]],
  ["ArrowDown", [0, -1]],
  ["KeyA", [-1, 0]],
  ["ArrowLeft", [-1, 0]],
  ["KeyD", [1, 0]],
  ["ArrowRight", [1, 0]],
]);

const SKILL_KEYS = new Map([
  ["Digit1", 0],
  ["Digit2", 1],
  ["Digit3", 2],
  ["Digit4", 3],
  ["Digit5", 4],
  ["Digit6", 5],
]);

export function createKeyboardMouseMapper({ targetWindow, bridge, isEnabled } = {}) {
  if (!targetWindow || !bridge) {
    return { dispose() {} };
  }

  const heldMove = new Set();
  let composing = false;

  function shouldIgnore(ev) {
    if (typeof isEnabled === "function" && !isEnabled()) return true;
    const snap = bridge.getSnapshot ? bridge.getSnapshot() : null;
    if (snap && snap.state && snap.state.scene !== "field") return true;
    if (composing || ev?.isComposing || ev?.keyCode === 229) return true;
    if (ev?.ctrlKey || ev?.metaKey || ev?.altKey) return true;
    if (isEditableElement(ev?.target) || isEditableElement(targetWindow.document?.activeElement)) {
      return true;
    }
    return false;
  }

  function flushMoveVector() {
    let dx = 0;
    let dy = 0;
    for (const code of heldMove) {
      const vec = MOVE_KEYS.get(code);
      if (vec) {
        dx += vec[0];
        dy += vec[1];
      }
    }
    const len = Math.hypot(dx, dy);
    if (len > 0.001) {
      bridge.setMoveVector(dx / len, dy / len);
    } else {
      bridge.setMoveVector(0, 0);
    }
  }

  function onCompositionStart() {
    composing = true;
  }

  function onCompositionEnd() {
    composing = false;
  }

  function onKeyDown(ev) {
    if (shouldIgnore(ev)) return;
    const code = ev.code || "";

    if (MOVE_KEYS.has(code)) {
      ev.preventDefault?.();
      if (!heldMove.has(code)) {
        heldMove.add(code);
        flushMoveVector();
      }
      return;
    }

    if (SKILL_KEYS.has(code)) {
      ev.preventDefault?.();
      bridge.castSkill(SKILL_KEYS.get(code));
      return;
    }

    if (code === "Space") {
      ev.preventDefault?.();
      bridge.basicAttack();
      return;
    }

    if (code === "Tab") {
      ev.preventDefault?.();
      bridge.lockTarget(0, true);
      return;
    }

    if (code === "KeyR" || code === "KeyT") {
      ev.preventDefault?.();
      bridge.castTranscendence();
      return;
    }

    if (code === "KeyQ") {
      ev.preventDefault?.();
      bridge.usePotion(0);
      return;
    }

    if (code === "KeyE") {
      ev.preventDefault?.();
      bridge.usePotion(1);
      return;
    }

    if (code === "KeyF") {
      ev.preventDefault?.();
      bridge.interactNpc(0);
    }
  }

  function onKeyUp(ev) {
    const code = ev?.code || "";
    if (heldMove.has(code)) {
      heldMove.delete(code);
      flushMoveVector();
    }
  }

  function onBlur() {
    if (heldMove.size > 0) {
      heldMove.clear();
      bridge.setMoveVector(0, 0);
    }
  }

  targetWindow.addEventListener("compositionstart", onCompositionStart);
  targetWindow.addEventListener("compositionend", onCompositionEnd);
  targetWindow.addEventListener("keydown", onKeyDown);
  targetWindow.addEventListener("keyup", onKeyUp);
  targetWindow.addEventListener("blur", onBlur);

  return {
    dispose() {
      onBlur();
      targetWindow.removeEventListener("compositionstart", onCompositionStart);
      targetWindow.removeEventListener("compositionend", onCompositionEnd);
      targetWindow.removeEventListener("keydown", onKeyDown);
      targetWindow.removeEventListener("keyup", onKeyUp);
      targetWindow.removeEventListener("blur", onBlur);
    },
  };
}
