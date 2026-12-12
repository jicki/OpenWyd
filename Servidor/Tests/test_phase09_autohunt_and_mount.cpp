#include "test_runner.h"

#include "Basedef.h"
#include "WydM/AutoHunt.h"

#include <cstdint>

namespace {

TEST_CASE(AutoHuntRejectsDeadStunnedSafeZoneAndNotPlaying) {
    wydm::AutoHuntController ctrl;
    wydm::AutoHuntConfig cfg{};
    cfg.enabled = true;
    cfg.hpThresholdPct = 70;
    cfg.mpThresholdPct = 50;
    cfg.searchRadius = 10;
    cfg.attackIntervalMs = 600;
    cfg.potionCooldownMs = 1500;
    ctrl.Configure(11, cfg);

    // Not playing
    {
        wydm::AutoHuntContext ctx{};
        ctx.nowMs = 1000;
        ctx.isPlaying = false;
        ctx.inSafeZone = false;
        ctx.isCrowdControlled = false;
        ctx.hp = 100;
        ctx.maxHp = 1000;
        ctx.mp = 50;
        ctx.maxMp = 500;
        const auto d = ctrl.Tick(11, ctx);
        EXPECT_FALSE(d.allowAttack);
        EXPECT_FALSE(d.useHpPotion);
        EXPECT_FALSE(d.useMpPotion);
        EXPECT_EQ(static_cast<int>(d.blockReason),
                  static_cast<int>(wydm::AutoHuntBlockReason::NotPlaying));
    }

    // Dead (hp <= 0)
    {
        wydm::AutoHuntContext ctx{};
        ctx.nowMs = 2000;
        ctx.isPlaying = true;
        ctx.inSafeZone = false;
        ctx.isCrowdControlled = false;
        ctx.hp = 0;
        ctx.maxHp = 1000;
        ctx.mp = 10;
        ctx.maxMp = 500;
        const auto d = ctrl.Tick(11, ctx);
        EXPECT_FALSE(d.allowAttack);
        EXPECT_FALSE(d.useHpPotion);
        EXPECT_FALSE(d.useMpPotion);
        EXPECT_EQ(static_cast<int>(d.blockReason),
                  static_cast<int>(wydm::AutoHuntBlockReason::Dead));
    }

    // Crowd-controlled (stunned/frozen)
    {
        wydm::AutoHuntContext ctx{};
        ctx.nowMs = 3000;
        ctx.isPlaying = true;
        ctx.inSafeZone = false;
        ctx.isCrowdControlled = true;
        ctx.hp = 200;
        ctx.maxHp = 1000;
        ctx.mp = 50;
        ctx.maxMp = 500;
        const auto d = ctrl.Tick(11, ctx);
        EXPECT_FALSE(d.allowAttack);
        EXPECT_FALSE(d.useHpPotion);
        EXPECT_FALSE(d.useMpPotion);
        EXPECT_EQ(static_cast<int>(d.blockReason),
                  static_cast<int>(wydm::AutoHuntBlockReason::CrowdControlled));
    }

    // Safe zone
    {
        wydm::AutoHuntContext ctx{};
        ctx.nowMs = 4000;
        ctx.isPlaying = true;
        ctx.inSafeZone = true;
        ctx.isCrowdControlled = false;
        ctx.hp = 200;
        ctx.maxHp = 1000;
        ctx.mp = 50;
        ctx.maxMp = 500;
        const auto d = ctrl.Tick(11, ctx);
        EXPECT_FALSE(d.allowAttack);
        EXPECT_FALSE(d.useHpPotion);
        EXPECT_FALSE(d.useMpPotion);
        EXPECT_EQ(static_cast<int>(d.blockReason),
                  static_cast<int>(wydm::AutoHuntBlockReason::SafeZone));
    }
}

TEST_CASE(AutoHuntClampsCadenceAndRadius) {
    wydm::AutoHuntController ctrl;
    wydm::AutoHuntConfig malicious{};
    malicious.enabled = true;
    malicious.hpThresholdPct = 100;
    malicious.mpThresholdPct = 250;
    malicious.searchRadius = 50;
    malicious.attackIntervalMs = 50;   // attempt speedhack < 600ms
    malicious.potionCooldownMs = 100;  // attempt potion spam < 1000ms
    malicious.autoUseSkill = 7;

    const auto clamped = ctrl.Configure(22, malicious);
    EXPECT_TRUE(clamped.enabled);
    EXPECT_EQ(static_cast<int>(clamped.hpThresholdPct), 95);
    EXPECT_EQ(static_cast<int>(clamped.mpThresholdPct), 95);
    EXPECT_EQ(static_cast<int>(clamped.searchRadius), static_cast<int>(wydm::kMaxAutoHuntRadius));
    EXPECT_EQ(static_cast<int>(clamped.attackIntervalMs), static_cast<int>(wydm::kMinAutoHuntIntervalMs));
    EXPECT_EQ(static_cast<int>(clamped.potionCooldownMs), 1000);
    EXPECT_EQ(static_cast<int>(clamped.autoUseSkill), 1);

    // Radius 0 must clamp up to 1
    wydm::AutoHuntConfig zeroRadius = clamped;
    zeroRadius.searchRadius = 0;
    const auto clampedMinRadius = ctrl.Configure(23, zeroRadius);
    EXPECT_EQ(static_cast<int>(clampedMinRadius.searchRadius), 1);

    wydm::AutoHuntContext ctx{};
    ctx.isPlaying = true;
    ctx.inSafeZone = false;
    ctx.isCrowdControlled = false;
    ctx.hp = 1000;
    ctx.maxHp = 1000;
    ctx.mp = 500;
    ctx.maxMp = 500;

    // First tick at t=1000ms allowed
    ctx.nowMs = 1000;
    const auto d1 = ctrl.Tick(22, ctx);
    EXPECT_TRUE(d1.allowAttack);
    EXPECT_EQ(static_cast<int>(d1.effectiveSearchRadius), 12);

    // Re-configuring must NOT reset attack cooldown
    ctrl.Configure(22, malicious);

    // Tick at t=1599ms (599ms elapsed < 600ms) MUST be rejected
    ctx.nowMs = 1599;
    const auto d2 = ctrl.Tick(22, ctx);
    EXPECT_FALSE(d2.allowAttack);
    EXPECT_EQ(static_cast<int>(d2.blockReason),
              static_cast<int>(wydm::AutoHuntBlockReason::AttackCooldown));

    // Tick at t=1600ms (600ms elapsed) allowed
    ctx.nowMs = 1600;
    const auto d3 = ctrl.Tick(22, ctx);
    EXPECT_TRUE(d3.allowAttack);
}

TEST_CASE(AutoHuntTriggersHpAndMpPotionsWithCooldown) {
    wydm::AutoHuntController ctrl;
    wydm::AutoHuntConfig cfg{};
    cfg.enabled = true;
    cfg.hpThresholdPct = 60;
    cfg.mpThresholdPct = 40;
    cfg.searchRadius = 8;
    cfg.attackIntervalMs = 800;
    cfg.potionCooldownMs = 2000;
    ctrl.Configure(33, cfg);

    wydm::AutoHuntContext ctx{};
    ctx.isPlaying = true;
    ctx.inSafeZone = false;
    ctx.isCrowdControlled = false;
    ctx.maxHp = 1000;
    ctx.maxMp = 500;

    // Above threshold: no potions
    ctx.nowMs = 1000;
    ctx.hp = 650; // 65% > 60%
    ctx.mp = 250; // 50% > 40%
    const auto d0 = ctrl.Tick(33, ctx);
    EXPECT_FALSE(d0.useHpPotion);
    EXPECT_FALSE(d0.useMpPotion);
    EXPECT_TRUE(d0.allowAttack);

    // HP drops to 60% (600/1000) and MP drops to 40% (200/500): both trigger once
    ctx.nowMs = 2000;
    ctx.hp = 600;
    ctx.mp = 200;
    const auto d1 = ctrl.Tick(33, ctx);
    EXPECT_TRUE(d1.useHpPotion);
    EXPECT_TRUE(d1.useMpPotion);

    // Within 2000ms potion cooldown (t=3500ms): MUST NOT trigger again
    ctx.nowMs = 3500;
    ctx.hp = 400;
    ctx.mp = 100;
    const auto d2 = ctrl.Tick(33, ctx);
    EXPECT_FALSE(d2.useHpPotion);
    EXPECT_FALSE(d2.useMpPotion);

    // After 2000ms cooldown expires (t=4000ms): triggers again
    ctx.nowMs = 4000;
    ctx.hp = 400;
    ctx.mp = 100;
    const auto d3 = ctrl.Tick(33, ctx);
    EXPECT_TRUE(d3.useHpPotion);
    EXPECT_TRUE(d3.useMpPotion);
}

TEST_CASE(AutoHuntClearOnLogoutResetsState) {
    wydm::AutoHuntController ctrl;
    wydm::AutoHuntConfig cfg{};
    cfg.enabled = true;
    cfg.searchRadius = 6;
    ctrl.Configure(44, cfg);
    EXPECT_TRUE(ctrl.HasConfig(44));
    EXPECT_TRUE(ctrl.GetConfig(44).enabled);

    ctrl.Clear(44);
    EXPECT_FALSE(ctrl.HasConfig(44));
    EXPECT_FALSE(ctrl.GetConfig(44).enabled);

    wydm::AutoHuntContext ctx{};
    ctx.nowMs = 5000;
    ctx.isPlaying = true;
    ctx.hp = 500;
    ctx.maxHp = 500;
    const auto d = ctrl.Tick(44, ctx);
    EXPECT_FALSE(d.allowAttack);
    EXPECT_EQ(static_cast<int>(d.blockReason),
              static_cast<int>(wydm::AutoHuntBlockReason::Disabled));
}

TEST_CASE(MountCombatAndFeedBoundaryProtection) {
    // 1. Overkill damage clamps HP to 0 (no negative underflow) and dismounts
    {
        const auto st = wydm::EvaluateMountCombatState(1200, 50, 999999, 0);
        EXPECT_EQ(st.hp, 0);
        EXPECT_EQ(st.feed, 0);
        EXPECT_FALSE(st.mounted);
        EXPECT_TRUE(st.dismounted);
        EXPECT_FALSE(st.feedConsumed);
    }

    // 2. Feeding live mount restores feed & HP without overflowing max bounds
    {
        const auto st = wydm::EvaluateMountCombatState(28000, 99, 0, 50);
        EXPECT_EQ(st.hp, wydm::kMaxMountHp);
        EXPECT_EQ(st.feed, wydm::kMaxMountFeed);
        EXPECT_TRUE(st.mounted);
        EXPECT_FALSE(st.dismounted);
        EXPECT_TRUE(st.feedConsumed);
    }

    // 3. Feeding already-full mount does not consume/duplicate feed
    {
        const auto st = wydm::EvaluateMountCombatState(wydm::kMaxMountHp, wydm::kMaxMountFeed, 0, 5);
        EXPECT_EQ(st.hp, wydm::kMaxMountHp);
        EXPECT_EQ(st.feed, wydm::kMaxMountFeed);
        EXPECT_TRUE(st.mounted);
        EXPECT_FALSE(st.dismounted);
        EXPECT_FALSE(st.feedConsumed);
    }

    // 4. Feeding dead mount (hp == 0) cannot revive it and does not consume feed
    {
        const auto st = wydm::EvaluateMountCombatState(0, 10, 0, 20);
        EXPECT_EQ(st.hp, 0);
        EXPECT_EQ(st.feed, 0);
        EXPECT_FALSE(st.mounted);
        EXPECT_TRUE(st.dismounted);
        EXPECT_FALSE(st.feedConsumed);
    }

    // 5. Starved mount (feed == 0) dismounts cleanly even with zero combat damage
    {
        const auto st = wydm::EvaluateMountCombatState(15000, 0, 0, 0);
        EXPECT_EQ(st.hp, 0);
        EXPECT_EQ(st.feed, 0);
        EXPECT_FALSE(st.mounted);
        EXPECT_TRUE(st.dismounted);
    }

    // 6. Negative damage/feed inputs cannot corrupt state
    {
        const auto st = wydm::EvaluateMountCombatState(10000, 40, -5000, -10);
        EXPECT_EQ(st.hp, 10000);
        EXPECT_EQ(st.feed, 40);
        EXPECT_TRUE(st.mounted);
        EXPECT_FALSE(st.dismounted);
        EXPECT_FALSE(st.feedConsumed);
    }
}

TEST_CASE(AutoHuntWirePacketLayout) {
    EXPECT_EQ(static_cast<uint16_t>(_MSG_AutoHuntConfig), static_cast<uint16_t>(0x4108u));
    EXPECT_EQ(sizeof(MSG_AutoHuntConfig), static_cast<size_t>(24u));
}

TEST_CASE(AutoHuntBlocksManualAttackInterleavingAndSharesCadence) {
    wydm::AutoHuntController ctrl;

    // External attack recorded before Auto-Hunt is configured must not mark config active,
    // yet must still prevent an immediate attack burst when Auto-Hunt is turned on right after.
    ctrl.RecordExternalAttack(55, 1000);
    EXPECT_FALSE(ctrl.HasConfig(55));
    EXPECT_FALSE(ctrl.IsEnabled(55));

    wydm::AutoHuntConfig cfg{};
    cfg.enabled = true;
    cfg.searchRadius = 8;
    cfg.attackIntervalMs = 600;
    ctrl.Configure(55, cfg);
    EXPECT_TRUE(ctrl.HasConfig(55));
    EXPECT_TRUE(ctrl.IsEnabled(55));

    wydm::AutoHuntContext ctx{};
    ctx.isPlaying = true;
    ctx.inSafeZone = false;
    ctx.isCrowdControlled = false;
    ctx.hp = 1000;
    ctx.maxHp = 1000;
    ctx.mp = 500;
    ctx.maxMp = 500;

    // 300ms after manual attack at t=1000: Auto-Hunt must wait
    ctx.nowMs = 1300;
    const auto d0 = ctrl.Tick(55, ctx);
    EXPECT_FALSE(d0.allowAttack);
    EXPECT_EQ(static_cast<int>(d0.blockReason),
              static_cast<int>(wydm::AutoHuntBlockReason::AttackCooldown));

    // At t=1600 (600ms elapsed): Auto-Hunt fires
    ctx.nowMs = 1600;
    const auto d1 = ctrl.Tick(55, ctx);
    EXPECT_TRUE(d1.allowAttack);

    // Client tries to interleave manual attack inside 600ms Auto-Hunt cadence -> BLOCKED
    EXPECT_FALSE(ctrl.CanManualAttack(55, 1800));
    EXPECT_FALSE(ctrl.CanManualAttack(55, 2199));

    // At t=2200 (600ms after Auto-Hunt attack): manual attack allowed
    EXPECT_TRUE(ctrl.CanManualAttack(55, 2200));
    ctrl.RecordExternalAttack(55, 2200);

    // Auto-Hunt tick 400ms later (t=2600) must respect manual attack cooldown
    ctx.nowMs = 2600;
    const auto d2 = ctrl.Tick(55, ctx);
    EXPECT_FALSE(d2.allowAttack);
    EXPECT_EQ(static_cast<int>(d2.blockReason),
              static_cast<int>(wydm::AutoHuntBlockReason::AttackCooldown));

    // At t=2800 (600ms after manual attack): idle Auto-Hunt tick with NO target in range
    // must NOT stamp Auto-Hunt attack cooldown or block subsequent manual attacks.
    ctx.nowMs = 2800;
    ctx.hasTarget = false;
    const auto dIdle = ctrl.Tick(55, ctx);
    EXPECT_FALSE(dIdle.allowAttack);
    EXPECT_EQ(static_cast<int>(dIdle.blockReason),
              static_cast<int>(wydm::AutoHuntBlockReason::NoTarget));
    EXPECT_TRUE(ctrl.CanManualAttack(55, 2850));

    // At t=2900 with a real target in range: Auto-Hunt fires and stamps cooldown
    ctx.nowMs = 2900;
    ctx.hasTarget = true;
    const auto d3 = ctrl.Tick(55, ctx);
    EXPECT_TRUE(d3.allowAttack);

    // Toggling Auto-Hunt OFF 50ms after an Auto-Hunt strike must STILL block manual attack
    // until the full attackIntervalMs (>= 600ms) has elapsed (no toggle-off bypass!).
    cfg.enabled = false;
    ctrl.Configure(55, cfg);
    EXPECT_FALSE(ctrl.IsEnabled(55));
    EXPECT_FALSE(ctrl.CanManualAttack(55, 2950));
    EXPECT_FALSE(ctrl.CanManualAttack(55, 3499));
    EXPECT_TRUE(ctrl.CanManualAttack(55, 3500));
}

TEST_CASE(AutoHuntSharesPotionCooldownWithManualPotionUse) {
    wydm::AutoHuntController ctrl;
    wydm::AutoHuntConfig cfg{};
    cfg.enabled = true;
    cfg.hpThresholdPct = 70;
    cfg.mpThresholdPct = 50;
    cfg.searchRadius = 8;
    cfg.attackIntervalMs = 600;
    cfg.potionCooldownMs = 2000;
    ctrl.Configure(66, cfg);

    // Manual HP potion consumed at t=1000ms
    ctrl.RecordExternalPotion(66, 1000, /*isHp=*/true, /*isMp=*/false);

    wydm::AutoHuntContext ctx{};
    ctx.isPlaying = true;
    ctx.inSafeZone = false;
    ctx.isCrowdControlled = false;
    ctx.hp = 400;   // 40% <= 70%
    ctx.maxHp = 1000;
    ctx.mp = 150;   // 30% <= 50%
    ctx.maxMp = 500;

    // At t=1500ms: HP potion blocked by shared cooldown (only 500ms since manual sip),
    // MP potion triggers normally.
    ctx.nowMs = 1500;
    const auto d1 = ctrl.Tick(66, ctx);
    EXPECT_FALSE(d1.useHpPotion);
    EXPECT_TRUE(d1.useMpPotion);

    // Manual MP potion consumed at t=1800ms extends MP cooldown
    ctrl.RecordExternalPotion(66, 1800, /*isHp=*/false, /*isMp=*/true);

    // At t=3000ms: HP cooldown expired (2000ms since t=1000), MP still on cooldown (1200ms since t=1800)
    ctx.nowMs = 3000;
    const auto d2 = ctrl.Tick(66, ctx);
    EXPECT_TRUE(d2.useHpPotion);
    EXPECT_FALSE(d2.useMpPotion);

    // At t=3800ms: MP cooldown expired (2000ms since t=1800)
    ctx.nowMs = 3800;
    const auto d3 = ctrl.Tick(66, ctx);
    EXPECT_FALSE(d3.useHpPotion);
    EXPECT_TRUE(d3.useMpPotion);
}

} // namespace
