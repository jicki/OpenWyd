#pragma once

#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace wydm {

constexpr uint16_t kMinAutoHuntIntervalMs = 600;
constexpr uint8_t  kMinAutoHuntRadius = 1;
constexpr uint8_t  kMaxAutoHuntRadius = 12;
constexpr uint8_t  kMaxAutoHuntPotionThresholdPct = 95;
constexpr uint16_t kMinAutoHuntPotionCooldownMs = 1000;

constexpr int32_t kMaxMountHp = 30000;
constexpr int32_t kMaxMountFeed = 100;
constexpr int32_t kMountHpPerFeedUnit = 2500;

struct AutoHuntConfig {
    bool     enabled          = false;
    uint8_t  hpThresholdPct   = 60;
    uint8_t  mpThresholdPct   = 35;
    uint8_t  searchRadius     = 8;
    uint16_t attackIntervalMs = 800;
    uint16_t potionCooldownMs = 2000;
    uint8_t  autoUseSkill     = 0;
};

struct AutoHuntContext {
    uint64_t nowMs             = 0;
    bool     isPlaying         = false;
    bool     inSafeZone        = false;
    bool     isCrowdControlled = false;
    bool     hasTarget         = true;
    int32_t  hp                = 0;
    int32_t  maxHp             = 0;
    int32_t  mp                = 0;
    int32_t  maxMp             = 0;
};

enum class AutoHuntBlockReason : uint8_t {
    None            = 0,
    Disabled        = 1,
    NotPlaying      = 2,
    Dead            = 3,
    CrowdControlled = 4,
    SafeZone        = 5,
    AttackCooldown  = 6,
    NoTarget        = 7,
};

struct AutoHuntDecision {
    bool                allowAttack           = false;
    bool                useHpPotion           = false;
    bool                useMpPotion           = false;
    uint8_t             effectiveSearchRadius = 0;
    uint8_t             autoUseSkill          = 0;
    AutoHuntBlockReason blockReason           = AutoHuntBlockReason::None;
};

AutoHuntConfig ClampAutoHuntConfig(const AutoHuntConfig& cfg);
int64_t AutoHuntNowMs();

class AutoHuntController {
public:
    static AutoHuntController& Default();

    AutoHuntConfig Configure(int conn, const AutoHuntConfig& cfg);
    void Clear(int conn);
    void ClearAll();

    bool HasConfig(int conn) const;
    bool IsEnabled(int conn) const;
    AutoHuntConfig GetConfig(int conn) const;

    bool CanManualAttack(int conn, int64_t nowMs) const;
    void RecordAutoHuntAttack(int conn, int64_t nowMs);
    void RecordExternalAttack(int conn, int64_t nowMs);
    void RecordExternalPotion(int conn, int64_t nowMs, bool isHp, bool isMp);

    AutoHuntDecision Tick(int conn, const AutoHuntContext& ctx);

private:
    struct ConnectionState {
        bool           configured          = false;
        AutoHuntConfig config{};
        bool           hasAttacked         = false;
        uint64_t       lastAttackMs        = 0;
        bool           hasAutoHuntAttacked = false;
        uint64_t       lastAutoHuntAttackMs = 0;
        bool           hasUsedHpPotion     = false;
        uint64_t       lastHpPotionMs      = 0;
        bool           hasUsedMpPotion     = false;
        uint64_t       lastMpPotionMs      = 0;
    };

    mutable std::mutex mutex_;
    std::unordered_map<int, ConnectionState> states_;
};

struct MountCombatState {
    int32_t hp           = 0;
    int32_t feed         = 0;
    bool    mounted      = false;
    bool    dismounted   = false;
    bool    feedConsumed = false;
};

MountCombatState EvaluateMountCombatState(int32_t mountHp,
                                          int32_t mountFeed,
                                          int32_t damageTaken,
                                          int32_t healFeed,
                                          int32_t maxMountHp = kMaxMountHp,
                                          int32_t maxMountFeed = kMaxMountFeed);

} // namespace wydm
