export function createPowerSaveOverlay({ rootDocument, bridge } = {}) {
  const doc = rootDocument;
  const root = doc.createElement("div");
  root.className = "wydm-powersave-overlay";
  root.hidden = true;

  for (const evType of ["pointerdown", "pointermove", "pointerup", "click"]) {
    root.addEventListener(evType, (ev) => ev.stopPropagation?.());
  }

  const card = doc.createElement("div");
  card.className = "wydm-powersave-card";
  const title = doc.createElement("div");
  title.className = "wydm-powersave-title";
  title.textContent = "省电挂机模式 (15 FPS)";
  const stats = doc.createElement("div");
  stats.className = "wydm-powersave-stats";
  const bars = doc.createElement("div");
  bars.className = "wydm-powersave-bars";

  const unlockBtn = doc.createElement("button");
  unlockBtn.type = "button";
  unlockBtn.className = "wydm-powersave-unlock";
  unlockBtn.setAttribute("data-action", "powersave-unlock");
  unlockBtn.textContent = "滑动或点击解锁";

  card.appendChild(title);
  card.appendChild(stats);
  card.appendChild(bars);
  card.appendChild(unlockBtn);
  root.appendChild(card);

  let active = false;
  let startedAt = 0;
  let startExp = 0;
  let startGold = 0;
  let slideStartX = null;

  function render(snapshot) {
    if (!active) return;
    const pl = snapshot?.state?.player || {};
    const elapsedSec = Math.max(0, Math.floor((Date.now() - startedAt) / 1000));
    const expGain = Math.max(0, Number(pl.exp || 0) - startExp);
    const goldGain = Math.max(0, Number(pl.gold || 0) - startGold);
    stats.textContent = `已挂机 ${elapsedSec}s · 经验 +${expGain} · 金币 +${goldGain}`;
    bars.textContent = `HP ${pl.hp || 0}/${pl.maxHp || 0} · MP ${pl.mp || 0}/${pl.maxMp || 0}`;
  }

  function enter() {
    if (active) return;
    active = true;
    startedAt = Date.now();
    const snap = bridge?.getSnapshot ? bridge.getSnapshot() : null;
    startExp = Number(snap?.state?.player?.exp || 0);
    startGold = Number(snap?.state?.player?.gold || 0);
    root.hidden = false;
    bridge?.setPowerSaveFps?.(15);
    render(snap);
  }

  function unlock() {
    if (!active) return;
    active = false;
    root.hidden = true;
    bridge?.setPowerSaveFps?.(0);
  }

  unlockBtn.addEventListener("click", unlock);
  unlockBtn.addEventListener("pointerdown", (ev) => {
    slideStartX = ev.clientX ?? 0;
  });
  unlockBtn.addEventListener("pointermove", (ev) => {
    if (slideStartX !== null && Math.abs((ev.clientX ?? 0) - slideStartX) >= 48) {
      slideStartX = null;
      unlock();
    }
  });
  unlockBtn.addEventListener("pointerup", () => {
    slideStartX = null;
  });

  return {
    root,
    enter,
    unlock,
    render,
    isActive: () => active,
    dispose() {
      if (active) unlock();
      root.remove();
    },
  };
}
