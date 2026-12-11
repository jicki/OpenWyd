#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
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
};

struct SidecarResult {
    bool ok = false;
    bool duplicateConflict = false;
    int statusCode = 0;
    std::string error;
};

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

    SidecarResult SyncSkillPreset(int64_t characterId, const SkillPresetSyncPayload& payload);
    SidecarResult RecordEnhanceTransfer(const EnhanceTransferSyncPayload& payload);
    SidecarResult SyncSeasonProgress(const SeasonProgressSyncPayload& payload);

    void SyncSkillPresetAsync(int64_t characterId, SkillPresetSyncPayload payload);
    void SyncSeasonProgressAsync(SeasonProgressSyncPayload payload);

    static bool IsValidSeasonIdToken(const std::string& seasonId) noexcept;
    static std::string EscapeJson(const std::string& input);
    static SidecarClient& DefaultClient();

private:
    ISidecarTransport* transport_;
};

} // namespace wydm
