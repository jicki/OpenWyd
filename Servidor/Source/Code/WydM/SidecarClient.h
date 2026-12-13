#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace wydm {

struct SidecarHttpRequest {
    std::string method;
    std::string path;
    std::string body;
};

struct SidecarHttpResponse {
    int statusCode = 0;
    std::string body;
    std::string error;
};

class ISidecarTransport {
public:
    virtual ~ISidecarTransport() = default;
    virtual SidecarHttpResponse Send(const SidecarHttpRequest& req) = 0;
};

class PosixHttpTransport final : public ISidecarTransport {
public:
    PosixHttpTransport(std::string host, uint16_t port, int timeoutMs = 1500);
    SidecarHttpResponse Send(const SidecarHttpRequest& req) override;

private:
    std::string host_;
    uint16_t port_;
    int timeoutMs_;
};

struct SkillPresetSyncPayload {
    int16_t presetIndex = 0;
    std::string name;
    std::vector<int32_t> hotbarSlots;
    bool isActive = false;
};

struct EnhanceTransferSyncPayload {
    std::string idempotencyKey;
    int64_t characterId = 0;
    int16_t sourceEnhanceLevel = 0;
    int16_t targetEnhanceLevel = 0;
    int32_t pityCounter = 0;
    std::vector<std::pair<std::string, int>> transferredAttrs;
    std::string status = "completed";
};

struct SeasonProgressSyncPayload {
    std::string seasonId;
    int64_t accountId = 0;
    int64_t points = 0;
    int32_t tier = 0;
    std::vector<std::string> claimedRewards;
    bool premiumUnlocked = false;
    int32_t missionDayKey = 0;
    std::array<int32_t, 5> dailyMissionPoints{};
    int32_t missionWeekKey = 0;
    int32_t weeklyPointsAwarded = 0;
};

struct ActiveSeasonPayload {
    uint32_t seasonId = 0;
    std::string name;
    bool active = false;
    bool isDefault = false;
    int64_t pointsPerTier = 0;
    uint16_t maxTier = 0;
};

struct ActiveSeasonResult {
    bool ok = false;
    int statusCode = 0;
    std::string error;
    ActiveSeasonPayload season{};
};

struct KefraStatePayload {
    bool isDead = false;
    int64_t killedAtEpoch = 0;
    int64_t resetAtEpoch = 0;
    int64_t buffExpiresEpoch = 0;
    int32_t killerGuildId = 0;
    bool buffActive = false;
};

struct KefraStateResult {
    bool ok = false;
    int statusCode = 0;
    std::string error;
    KefraStatePayload state{};
};

struct RoyalArenaResultPayload {
    std::string matchId;
    int64_t winnerCharacterId = 0;
    int32_t participantCount = 0;
    int32_t durationSec = 0;
    int32_t winnerTeam = -1;
    int32_t teamAScore = 0;
    int32_t teamBScore = 0;
    int32_t mvpPlayerId = 0;
};

struct SidecarResult {
    bool ok = false;
    bool duplicateConflict = false;
    int statusCode = 0;
    std::string error;
};

struct HydratedSessionData {
    int64_t accountId = 0;
    int64_t characterId = 0;
    std::vector<SkillPresetSyncPayload> presets;
    int32_t pityCounter = 0;
    uint32_t seasonId = 1;
    int64_t seasonPoints = 0;
    uint16_t seasonTier = 0;
    bool seasonPremiumUnlocked = false;
    uint64_t freeClaimedBitmap = 0;
    uint64_t premiumClaimedBitmap = 0;
    std::vector<std::string> claimedRewards;
    int32_t missionDayKey = 0;
    std::array<int32_t, 5> dailyMissionPoints{};
    int32_t missionWeekKey = 0;
    int32_t weeklyPointsAwarded = 0;
};

struct HydratedSessionResult {
    int conn = 0;
    uint64_t generation = 0;
    bool ok = false;
    int statusCode = 0;
    std::string error;
    HydratedSessionData data{};
};

struct QuestStatePayload {
    bool hasActive = false;
    int32_t questId = 0;
    std::string titleZh;
    uint8_t objectiveTypeCode = 0;
    uint8_t statusCode = 0;
    int32_t progressCount = 0;
    int32_t targetCount = 0;
    int32_t targetX = 0;
    int32_t targetY = 0;
    bool warpAllowed = false;
    uint32_t rewardExp = 0;
    uint32_t rewardGold = 0;
    uint16_t rewardItemId = 0;
    uint16_t rewardItemQty = 0;
    int32_t completedCount = 0;
};

struct QuestStateResult {
    bool ok = false;
    bool advanced = false;
    int statusCode = 0;
    std::string error;
    QuestStatePayload state{};
};

struct QuestClaimResult {
    bool ok = false;
    bool alreadyClaimed = false;
    int statusCode = 0;
    std::string error;
    int32_t questId = 0;
    uint32_t rewardExp = 0;
    uint32_t rewardGold = 0;
    uint16_t rewardItemId = 0;
    uint16_t rewardItemQty = 0;
    QuestStatePayload nextQuest{};
};

struct QuestWarpResult {
    bool ok = false;
    bool forbidden = false;
    int statusCode = 0;
    std::string error;
    int32_t targetX = 0;
    int32_t targetY = 0;
};

template <typename GrantExpFn, typename GrantGoldFn, typename GrantItemFn>
inline bool ApplyQuestClaimReward(const QuestClaimResult& claim,
                                  GrantExpFn&& grantExp,
                                  GrantGoldFn&& grantGold,
                                  GrantItemFn&& grantItem) {
    if (!claim.ok || claim.alreadyClaimed || claim.statusCode != 200) {
        return false;
    }
    if (claim.rewardExp > 0) {
        grantExp(claim.rewardExp);
    }
    if (claim.rewardGold > 0) {
        grantGold(claim.rewardGold);
    }
    if (claim.rewardItemId > 0 && claim.rewardItemQty > 0) {
        grantItem(claim.rewardItemId, claim.rewardItemQty);
    }
    return true;
}

struct LiveOpsAnnouncementPayload {
    int64_t id = 0;
    std::string title;
    std::string body;
    std::string category;
    int32_t priority = 0;
    std::string updatedAt;
};

struct LiveOpsRuntimePayload {
    int64_t configVersion = 0;
    bool hasActiveSeason = false;
    ActiveSeasonPayload activeSeason{};
    float expMultiplier = 1.0f;
    float dropMultiplier = 1.0f;
    std::vector<LiveOpsAnnouncementPayload> marqueeAnnouncements;
};

struct LiveOpsRuntimeResult {
    bool ok = false;
    int statusCode = 0;
    std::string error;
    LiveOpsRuntimePayload config{};
};

struct MailItemPayload {
    uint32_t mailId = 0;
    std::string scope;
    std::string senderName;
    std::string title;
    std::string body;
    bool read = false;
    bool claimed = false;
    bool hasAttachment = false;
    uint32_t rewardExp = 0;
    uint32_t rewardGold = 0;
    uint16_t rewardItemId = 0;
    uint16_t rewardItemQty = 0;
};

struct MailListResult {
    bool ok = false;
    int statusCode = 0;
    std::string error;
    uint16_t unreadCount = 0;
    std::vector<MailItemPayload> mails;
};

struct MailClaimResult {
    bool ok = false;
    bool duplicateConflict = false;
    bool inventoryFull = false;
    bool notFound = false;
    int statusCode = 0;
    std::string error;
    uint32_t mailId = 0;
    uint32_t rewardExp = 0;
    uint32_t rewardGold = 0;
    uint16_t rewardItemId = 0;
    uint16_t rewardItemQty = 0;
};

template <typename GrantExpFn, typename GrantGoldFn, typename GrantItemFn>
inline bool ApplyMailClaimReward(const MailClaimResult& claim,
                                 GrantExpFn&& grantExp,
                                 GrantGoldFn&& grantGold,
                                 GrantItemFn&& grantItem) {
    if (!claim.ok || claim.duplicateConflict || claim.inventoryFull || claim.notFound || claim.statusCode != 200) {
        return false;
    }
    if (claim.rewardExp > 0) {
        grantExp(claim.rewardExp);
    }
    if (claim.rewardGold > 0) {
        grantGold(claim.rewardGold);
    }
    if (claim.rewardItemId > 0 && claim.rewardItemQty > 0) {
        grantItem(claim.rewardItemId, claim.rewardItemQty);
    }
    return true;
}

class AsyncSidecarDispatcher {
public:
    explicit AsyncSidecarDispatcher(size_t maxQueueSize = 1024);
    ~AsyncSidecarDispatcher();

    AsyncSidecarDispatcher(const AsyncSidecarDispatcher&) = delete;
    AsyncSidecarDispatcher& operator=(const AsyncSidecarDispatcher&) = delete;

    bool Enqueue(std::function<void()> task);

private:
    void WorkerLoop();

    size_t maxQueueSize_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> queue_;
    bool stop_ = false;
    std::thread worker_;
};

class SidecarClient {
public:
    explicit SidecarClient(ISidecarTransport* transport);
    ~SidecarClient();

    SidecarClient(const SidecarClient&) = delete;
    SidecarClient& operator=(const SidecarClient&) = delete;

    SidecarResult SyncSkillPreset(int64_t characterId, const SkillPresetSyncPayload& payload);
    SidecarResult RecordEnhanceTransfer(const EnhanceTransferSyncPayload& payload);
    SidecarResult SyncSeasonProgress(const SeasonProgressSyncPayload& payload);
    ActiveSeasonResult GetActiveSeason();
    KefraStateResult GetKefraState();
    SidecarResult PutKefraState(const KefraStatePayload& payload);
    SidecarResult RecordRoyalArenaResult(const RoyalArenaResultPayload& payload);
    HydratedSessionResult ResolveSession(int conn,
                                         uint64_t generation,
                                         const std::string& accountName,
                                         int slot,
                                         const std::string& seasonId = "season-1");

    void SyncSkillPresetAsync(int64_t characterId, SkillPresetSyncPayload payload);
    void SyncSeasonProgressAsync(SeasonProgressSyncPayload payload);
    void PutKefraStateAsync(KefraStatePayload payload);
    void RecordRoyalArenaResultAsync(RoyalArenaResultPayload payload);
    void ResolveSessionAsync(int conn,
                             uint64_t generation,
                             std::string accountName,
                             int slot,
                             std::string seasonId = "season-1");
    std::vector<HydratedSessionResult> DrainHydratedSessions();

    static bool IsValidSeasonIdToken(const std::string& seasonId) noexcept;
    static std::string EscapeJson(const std::string& input);
    static std::string UrlEncode(const std::string& input);
    static std::string DecodeChunkedBody(const std::string& body);
    static bool ParseHydratedSessionJson(const std::string& json, HydratedSessionData& out);
    static bool ParseActiveSeasonJson(const std::string& json, ActiveSeasonPayload& out);
    static bool ParseKefraStateJson(const std::string& json, KefraStatePayload& out);
    QuestStateResult GetQuestState(int64_t characterId);
    QuestStateResult PostQuestEvent(int64_t characterId,
                                    const std::string& eventType,
                                    int32_t delta = 1,
                                    int32_t value = 0);
    QuestClaimResult ClaimQuestReward(int64_t characterId, int32_t questId);
    QuestWarpResult RequestQuestWarp(int64_t characterId, int32_t questId);

    LiveOpsRuntimeResult FetchLiveOpsRuntimeConfig();
    void FetchLiveOpsRuntimeConfigAsync();
    std::optional<LiveOpsRuntimeResult> DrainLiveOpsRuntimeConfig();
    MailListResult ListMails(int64_t characterId);
    SidecarResult MarkMailRead(int64_t characterId, uint32_t mailId);
    MailClaimResult ClaimMail(int64_t characterId, uint32_t mailId, int freeCarrySlots);
    SidecarResult DeleteMail(int64_t characterId, uint32_t mailId);
    static bool ParseLiveOpsRuntimeConfigJson(const std::string& json, LiveOpsRuntimePayload& out);

    static SidecarClient& DefaultClient();

private:
    AsyncSidecarDispatcher& Dispatcher();

    ISidecarTransport* transport_;
    std::mutex hydratedMu_;
    std::deque<HydratedSessionResult> hydratedQueue_;
    std::atomic<bool> runtimeConfigInFlight_{false};
    std::mutex runtimeConfigMu_;
    std::optional<LiveOpsRuntimeResult> pendingRuntimeConfig_;
    std::mutex dispatcherMu_;
    std::unique_ptr<AsyncSidecarDispatcher> dispatcher_;
};

} // namespace wydm
