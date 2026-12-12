#include "WydM/AutoHunt.h"

#include <algorithm>
#include <chrono>

namespace wydm {

int64_t AutoHuntNowMs() {
    return static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

AutoHuntConfig ClampAutoHuntConfig(const AutoHuntConfig& cfg) {
    AutoHuntConfig out{};
    out.enabled = cfg.enabled;
    out.hpThresholdPct = std::min<uint8_t>(cfg.hpThresholdPct, kMaxAutoHuntPotionThresholdPct);
    out.mpThresholdPct = std::min<uint8_t>(cfg.mpThresholdPct, kMaxAutoHuntPotionThresholdPct);
    out.searchRadius = std::clamp<uint8_t>(cfg.searchRadius, kMinAutoHuntRadius, kMaxAutoHuntRadius);
    out.attackIntervalMs = std::max<uint16_t>(cfg.attackIntervalMs, kMinAutoHuntIntervalMs);
    out.potionCooldownMs = std::max<uint16_t>(cfg.potionCooldownMs, kMinAutoHuntPotionCooldownMs);
    out.autoUseSkill = cfg.autoUseSkill != 0 ? 1u : 0u;
    return out;
}

AutoHuntController& AutoHuntController::Default() {
    static AutoHuntController instance;
    return instance;
}

AutoHuntConfig AutoHuntController::Configure(int conn, const AutoHuntConfig& cfg) {
    AutoHuntConfig clamped = ClampAutoHuntConfig(cfg);
    if (conn <= 0) {
        clamped.enabled = false;
        return clamped;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto& state = states_[conn];
    // Preserve attack/potion cooldown timestamps so re-configuring or toggling
    // cannot reset server-enforced rate limits.
    state.configured = true;
    state.config = clamped;
    return clamped;
}

void AutoHuntController::Clear(int conn) {
    std::lock_guard<std::mutex> lock(mutex_);
    states_.erase(conn);
}

void AutoHuntController::ClearAll() {
    std::lock_guard<std::mutex> lock(mutex_);
    states_.clear();
}

bool AutoHuntController::HasConfig(int conn) const {
    if (conn <= 0) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = states_.find(conn);
    return it != states_.end() && it->second.configured;
}

bool AutoHuntController::IsEnabled(int conn) const {
    if (conn <= 0) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = states_.find(conn);
    return it != states_.end() && it->second.configured && it->second.config.enabled;
}

AutoHuntConfig AutoHuntController::GetConfig(int conn) const {
    if (conn <= 0) {
        return AutoHuntConfig{};
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = states_.find(conn);
    if (it == states_.end() || !it->second.configured) {
        return AutoHuntConfig{};
    }
    return it->second.config;
}

bool AutoHuntController::CanManualAttack(int conn, int64_t nowMs) const {
    if (conn <= 0 || nowMs < 0) {
        return true;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = states_.find(conn);
    if (it == states_.end() || !it->second.hasAutoHuntAttacked) {
        return true;
    }
    const ConnectionState& state = it->second;
    const uint64_t now = static_cast<uint64_t>(nowMs);
    // Enforce regardless of whether Auto-Hunt is currently enabled so toggling off
    // right after an Auto-Hunt strike cannot bypass the attack cadence.
    const uint64_t effectiveIntervalMs =
        static_cast<uint64_t>(std::max<uint16_t>(state.config.attackIntervalMs, kMinAutoHuntIntervalMs));
    return now >= state.lastAutoHuntAttackMs &&
           (now - state.lastAutoHuntAttackMs) >= effectiveIntervalMs;
}

void AutoHuntController::RecordAutoHuntAttack(int conn, int64_t nowMs) {
    if (conn <= 0 || nowMs < 0) {
        return;
    }
    const uint64_t now = static_cast<uint64_t>(nowMs);
    std::lock_guard<std::mutex> lock(mutex_);
    auto& state = states_[conn];
    if (!state.hasAutoHuntAttacked || now >= state.lastAutoHuntAttackMs) {
        state.hasAutoHuntAttacked = true;
        state.lastAutoHuntAttackMs = now;
    }
    if (!state.hasAttacked || now >= state.lastAttackMs) {
        state.hasAttacked = true;
        state.lastAttackMs = now;
    }
}

void AutoHuntController::RecordExternalAttack(int conn, int64_t nowMs) {
    if (conn <= 0 || nowMs < 0) {
        return;
    }
    const uint64_t now = static_cast<uint64_t>(nowMs);
    std::lock_guard<std::mutex> lock(mutex_);
    auto& state = states_[conn];
    if (!state.hasAttacked || now >= state.lastAttackMs) {
        state.hasAttacked = true;
        state.lastAttackMs = now;
    }
}

void AutoHuntController::RecordExternalPotion(int conn, int64_t nowMs, bool isHp, bool isMp) {
    if (conn <= 0 || nowMs < 0 || (!isHp && !isMp)) {
        return;
    }
    const uint64_t now = static_cast<uint64_t>(nowMs);
    std::lock_guard<std::mutex> lock(mutex_);
    auto& state = states_[conn];
    if (isHp && (!state.hasUsedHpPotion || now >= state.lastHpPotionMs)) {
        state.hasUsedHpPotion = true;
        state.lastHpPotionMs = now;
    }
    if (isMp && (!state.hasUsedMpPotion || now >= state.lastMpPotionMs)) {
        state.hasUsedMpPotion = true;
        state.lastMpPotionMs = now;
    }
}

AutoHuntDecision AutoHuntController::Tick(int conn, const AutoHuntContext& ctx) {
    AutoHuntDecision decision{};
    if (conn <= 0) {
        decision.blockReason = AutoHuntBlockReason::Disabled;
        return decision;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = states_.find(conn);
    if (it == states_.end() || !it->second.configured || !it->second.config.enabled) {
        decision.blockReason = AutoHuntBlockReason::Disabled;
        return decision;
    }

    ConnectionState& state = it->second;
    const AutoHuntConfig& cfg = state.config;

    if (!ctx.isPlaying) {
        decision.blockReason = AutoHuntBlockReason::NotPlaying;
        return decision;
    }
    if (ctx.hp <= 0) {
        decision.blockReason = AutoHuntBlockReason::Dead;
        return decision;
    }
    if (ctx.isCrowdControlled) {
        decision.blockReason = AutoHuntBlockReason::CrowdControlled;
        return decision;
    }
    if (ctx.inSafeZone) {
        decision.blockReason = AutoHuntBlockReason::SafeZone;
        return decision;
    }

    // Evaluate HP auto-potion with integer percentage and cooldown gating.
    if (ctx.hp > 0 && ctx.maxHp > 0 && cfg.hpThresholdPct > 0) {
        const int64_t hpPct =
            (static_cast<int64_t>(ctx.hp) * 100) / static_cast<int64_t>(ctx.maxHp);
        const bool hpCooldownReady =
            !state.hasUsedHpPotion ||
            (ctx.nowMs >= state.lastHpPotionMs &&
             (ctx.nowMs - state.lastHpPotionMs) >= static_cast<uint64_t>(cfg.potionCooldownMs));
        if (hpPct <= static_cast<int64_t>(cfg.hpThresholdPct) && hpCooldownReady) {
            decision.useHpPotion = true;
            state.hasUsedHpPotion = true;
            state.lastHpPotionMs = ctx.nowMs;
        }
    }

    // Evaluate MP auto-potion with integer percentage and cooldown gating.
    if (ctx.mp >= 0 && ctx.maxMp > 0 && cfg.mpThresholdPct > 0) {
        const int64_t mpPct =
            (static_cast<int64_t>(ctx.mp) * 100) / static_cast<int64_t>(ctx.maxMp);
        const bool mpCooldownReady =
            !state.hasUsedMpPotion ||
            (ctx.nowMs >= state.lastMpPotionMs &&
             (ctx.nowMs - state.lastMpPotionMs) >= static_cast<uint64_t>(cfg.potionCooldownMs));
        if (mpPct <= static_cast<int64_t>(cfg.mpThresholdPct) && mpCooldownReady) {
            decision.useMpPotion = true;
            state.hasUsedMpPotion = true;
            state.lastMpPotionMs = ctx.nowMs;
        }
    }

    // Strictly enforce server-side attack interval >= kMinAutoHuntIntervalMs (600ms).
    const uint64_t effectiveIntervalMs =
        static_cast<uint64_t>(std::max<uint16_t>(cfg.attackIntervalMs, kMinAutoHuntIntervalMs));
    const bool attackReady =
        !state.hasAttacked ||
        (ctx.nowMs >= state.lastAttackMs &&
         (ctx.nowMs - state.lastAttackMs) >= effectiveIntervalMs);

    if (!attackReady) {
        decision.blockReason = AutoHuntBlockReason::AttackCooldown;
        return decision;
    }

    if (!ctx.hasTarget) {
        decision.blockReason = AutoHuntBlockReason::NoTarget;
        return decision;
    }

    decision.allowAttack = true;
    decision.effectiveSearchRadius =
        std::clamp<uint8_t>(cfg.searchRadius, kMinAutoHuntRadius, kMaxAutoHuntRadius);
    decision.autoUseSkill = cfg.autoUseSkill != 0 ? 1u : 0u;
    decision.blockReason = AutoHuntBlockReason::None;
    state.hasAttacked = true;
    state.lastAttackMs = ctx.nowMs;
    state.hasAutoHuntAttacked = true;
    state.lastAutoHuntAttackMs = ctx.nowMs;
    return decision;
}

MountCombatState EvaluateMountCombatState(int32_t mountHp,
                                          int32_t mountFeed,
                                          int32_t damageTaken,
                                          int32_t healFeed,
                                          int32_t maxMountHp,
                                          int32_t maxMountFeed) {
    MountCombatState out{};

    const int32_t boundedMaxHp =
        (maxMountHp > 0) ? std::min<int32_t>(maxMountHp, kMaxMountHp) : kMaxMountHp;
    const int32_t boundedMaxFeed =
        (maxMountFeed > 0) ? std::min<int32_t>(maxMountFeed, kMaxMountFeed) : kMaxMountFeed;

    int32_t hp = std::clamp<int32_t>(mountHp, 0, boundedMaxHp);
    int32_t feed = std::clamp<int32_t>(mountFeed, 0, boundedMaxFeed);
    const int32_t dmg = damageTaken > 0 ? damageTaken : 0;
    const int32_t feedAdd = healFeed > 0 ? healFeed : 0;

    // A dead mount (hp == 0) cannot be fed or remain mounted; must be resurrected separately.
    if (hp <= 0) {
        out.hp = 0;
        out.feed = 0;
        out.mounted = false;
        out.dismounted = true;
        out.feedConsumed = false;
        return out;
    }

    // Apply feeding safely without overflowing max HP / max feed or wasting items when full.
    if (feedAdd > 0 && (hp < boundedMaxHp || feed < boundedMaxFeed)) {
        const int64_t nextFeed =
            static_cast<int64_t>(feed) + static_cast<int64_t>(feedAdd);
        feed = static_cast<int32_t>(
            std::min<int64_t>(nextFeed, static_cast<int64_t>(boundedMaxFeed)));

        const int64_t hpGain =
            static_cast<int64_t>(feedAdd) * static_cast<int64_t>(kMountHpPerFeedUnit);
        const int64_t nextHp = static_cast<int64_t>(hp) + hpGain;
        hp = static_cast<int32_t>(
            std::min<int64_t>(nextHp, static_cast<int64_t>(boundedMaxHp)));
        out.feedConsumed = true;
    }

    // Starved mount cannot stay active in combat.
    if (feed <= 0) {
        out.hp = 0;
        out.feed = 0;
        out.mounted = false;
        out.dismounted = true;
        return out;
    }

    // Apply combat damage without signed underflow.
    if (dmg > 0) {
        const int64_t remainingHp =
            static_cast<int64_t>(hp) - static_cast<int64_t>(dmg);
        hp = remainingHp > 0 ? static_cast<int32_t>(remainingHp) : 0;
    }

    if (hp <= 0) {
        out.hp = 0;
        out.feed = 0;
        out.mounted = false;
        out.dismounted = true;
        return out;
    }

    out.hp = hp;
    out.feed = feed;
    out.mounted = true;
    out.dismounted = false;
    return out;
}

} // namespace wydm
