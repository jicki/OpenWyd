#include "WydM/SidecarClient.h"

#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <netdb.h>
#include <sstream>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace wydm {

namespace {

AsyncSidecarDispatcher& DefaultAsyncDispatcher() {
    static AsyncSidecarDispatcher dispatcher(1024);
    return dispatcher;
}

} // namespace

AsyncSidecarDispatcher::AsyncSidecarDispatcher(size_t maxQueueSize)
    : maxQueueSize_(maxQueueSize), worker_(&AsyncSidecarDispatcher::WorkerLoop, this) {}

AsyncSidecarDispatcher::~AsyncSidecarDispatcher() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

bool AsyncSidecarDispatcher::Enqueue(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (stop_ || queue_.size() >= maxQueueSize_) {
            return false;
        }
        queue_.push_back(std::move(task));
    }
    cv_.notify_one();
    return true;
}

void AsyncSidecarDispatcher::WorkerLoop() {
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mu_);
            cv_.wait(lock, [this]() { return stop_ || !queue_.empty(); });
            if (stop_ && queue_.empty()) {
                return;
            }
            task = std::move(queue_.front());
            queue_.pop_front();
        }
        if (task) {
            task();
        }
    }
}

PosixHttpTransport::PosixHttpTransport(std::string host, uint16_t port, int timeoutMs)
    : host_(std::move(host)), port_(port), timeoutMs_(timeoutMs) {}

SidecarHttpResponse PosixHttpTransport::Send(const SidecarHttpRequest& req) {
    SidecarHttpResponse resp{};

    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo* res = nullptr;
    std::string portStr = std::to_string(port_);
    if (getaddrinfo(host_.c_str(), portStr.c_str(), &hints, &res) != 0 || res == nullptr) {
        resp.error = "dns resolution failed";
        return resp;
    }

    int fd = -1;
    for (struct addrinfo* rp = res; rp != nullptr; rp = rp->ai_next) {
        fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (fd < 0) {
            continue;
        }
        struct timeval tv{};
        tv.tv_sec = timeoutMs_ / 1000;
        tv.tv_usec = (timeoutMs_ % 1000) * 1000;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        int rc = -1;
        do {
            rc = connect(fd, rp->ai_addr, rp->ai_addrlen);
        } while (rc < 0 && errno == EINTR);
        if (rc == 0) {
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd < 0) {
        resp.error = "connect failed";
        return resp;
    }

    std::ostringstream wire;
    wire << req.method << " " << req.path << " HTTP/1.1\r\n"
         << "Host: " << host_ << ":" << port_ << "\r\n"
         << "Content-Type: application/json\r\n"
         << "Content-Length: " << req.body.size() << "\r\n"
         << "Connection: close\r\n\r\n"
         << req.body;
    std::string payload = wire.str();

    size_t sentTotal = 0;
    while (sentTotal < payload.size()) {
        ssize_t n = send(fd, payload.data() + sentTotal, payload.size() - sentTotal, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            close(fd);
            resp.error = "send failed";
            return resp;
        }
        if (n == 0) {
            close(fd);
            resp.error = "peer closed during send";
            return resp;
        }
        sentTotal += static_cast<size_t>(n);
    }

    std::string rawResp;
    char buf[1024];
    for (;;) {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            resp.error = "recv failed";
            break;
        }
        if (n == 0) {
            break;
        }
        rawResp.append(buf, static_cast<size_t>(n));
        if (rawResp.size() > 65536) {
            break;
        }
    }
    close(fd);

    if (rawResp.rfind("HTTP/1.", 0) == 0) {
        size_t firstSpace = rawResp.find(' ');
        if (firstSpace != std::string::npos && firstSpace + 4 <= rawResp.size()) {
            resp.statusCode = std::atoi(rawResp.c_str() + firstSpace + 1);
        }
    } else if (resp.error.empty()) {
        resp.error = "invalid HTTP response line";
    }

    size_t bodyPos = rawResp.find("\r\n\r\n");
    if (bodyPos != std::string::npos) {
        resp.body = rawResp.substr(bodyPos + 4);
    }
    return resp;
}

SidecarClient::SidecarClient(ISidecarTransport* transport) : transport_(transport) {}

bool SidecarClient::IsValidSeasonIdToken(const std::string& seasonId) noexcept {
    if (seasonId.empty() || seasonId.size() > 64) {
        return false;
    }
    for (unsigned char c : seasonId) {
        if (!(std::isalnum(c) || c == '-' || c == '_')) {
            return false;
        }
    }
    return true;
}

std::string SidecarClient::EscapeJson(const std::string& input) {
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char c : input) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char hex[7];
                    std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned int>(c));
                    out += hex;
                } else {
                    // Preserve printable ASCII and UTF-8 continuation/multibyte bytes.
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

SidecarResult SidecarClient::SyncSkillPreset(int64_t characterId, const SkillPresetSyncPayload& payload) {
    SidecarResult result{};
    if (transport_ == nullptr || characterId <= 0) {
        result.error = "invalid transport or character id";
        return result;
    }

    std::ostringstream json;
    json << "{\"preset_index\":" << payload.presetIndex
         << ",\"name\":\"" << EscapeJson(payload.name) << "\""
         << ",\"hotbar_slots\":[";
    for (size_t i = 0; i < payload.hotbarSlots.size(); ++i) {
        if (i > 0) {
            json << ",";
        }
        json << payload.hotbarSlots[i];
    }
    json << "],\"is_active\":" << (payload.isActive ? "true" : "false") << "}";

    SidecarHttpRequest req{
        "PUT",
        "/v1/characters/" + std::to_string(characterId) + "/skill-presets",
        json.str(),
    };
    SidecarHttpResponse resp = transport_->Send(req);
    result.statusCode = resp.statusCode;
    result.ok = (resp.statusCode >= 200 && resp.statusCode < 300);
    result.error = resp.error;
    return result;
}

SidecarResult SidecarClient::RecordEnhanceTransfer(const EnhanceTransferSyncPayload& payload) {
    SidecarResult result{};
    if (transport_ == nullptr || payload.idempotencyKey.empty() || payload.characterId <= 0) {
        result.error = "invalid enhance transfer payload";
        return result;
    }

    std::ostringstream json;
    json << "{\"idempotency_key\":\"" << EscapeJson(payload.idempotencyKey) << "\""
         << ",\"character_id\":" << payload.characterId
         << ",\"source_enhance_level\":" << payload.sourceEnhanceLevel
         << ",\"target_enhance_level\":" << payload.targetEnhanceLevel
         << ",\"pity_counter\":" << payload.pityCounter
         << ",\"transferred_attrs\":{";
    for (size_t i = 0; i < payload.transferredAttrs.size(); ++i) {
        if (i > 0) {
            json << ",";
        }
        json << "\"" << EscapeJson(payload.transferredAttrs[i].first) << "\":"
             << payload.transferredAttrs[i].second;
    }
    json << "},\"status\":\"" << EscapeJson(payload.status) << "\"}";

    SidecarHttpRequest req{"POST", "/v1/items/enhance-transfer", json.str()};
    SidecarHttpResponse resp = transport_->Send(req);
    result.statusCode = resp.statusCode;
    result.duplicateConflict = (resp.statusCode == 409);
    result.ok = (resp.statusCode >= 200 && resp.statusCode < 300);
    result.error = resp.error;
    return result;
}

SidecarResult SidecarClient::SyncSeasonProgress(const SeasonProgressSyncPayload& payload) {
    SidecarResult result{};
    if (transport_ == nullptr || !IsValidSeasonIdToken(payload.seasonId) || payload.accountId <= 0) {
        result.error = "invalid season progress payload";
        return result;
    }

    std::ostringstream json;
    json << "{\"account_id\":" << payload.accountId
         << ",\"points\":" << payload.points
         << ",\"tier\":" << payload.tier
         << ",\"claimed_rewards\":[";
    for (size_t i = 0; i < payload.claimedRewards.size(); ++i) {
        if (i > 0) {
            json << ",";
        }
        json << "\"" << EscapeJson(payload.claimedRewards[i]) << "\"";
    }
    json << "],\"extra_data\":{\"premium_unlocked\":"
         << (payload.premiumUnlocked ? "true" : "false") << "}}";

    SidecarHttpRequest req{
        "PUT",
        "/v1/seasons/" + payload.seasonId + "/progress",
        json.str(),
    };
    SidecarHttpResponse resp = transport_->Send(req);
    result.statusCode = resp.statusCode;
    result.ok = (resp.statusCode >= 200 && resp.statusCode < 300);
    result.error = resp.error;
    return result;
}

void SidecarClient::SyncSkillPresetAsync(int64_t characterId, SkillPresetSyncPayload payload) {
    if (characterId <= 0 || transport_ == nullptr) {
        return;
    }
    DefaultAsyncDispatcher().Enqueue([this, characterId, p = std::move(payload)]() {
        (void)this->SyncSkillPreset(characterId, p);
    });
}

void SidecarClient::SyncSeasonProgressAsync(SeasonProgressSyncPayload payload) {
    if (!IsValidSeasonIdToken(payload.seasonId) || payload.accountId <= 0 || transport_ == nullptr) {
        return;
    }
    DefaultAsyncDispatcher().Enqueue([this, p = std::move(payload)]() {
        (void)this->SyncSeasonProgress(p);
    });
}

SidecarClient& SidecarClient::DefaultClient() {
    static PosixHttpTransport defaultTransport = []() {
        const char* envHost = std::getenv("OPENWYD_SIDECAR_HOST");
        const char* envPort = std::getenv("OPENWYD_SIDECAR_PORT");
        std::string host = (envHost && envHost[0] != '\0') ? envHost : "127.0.0.1";
        uint16_t port = 7515;
        if (envPort && envPort[0] != '\0') {
            long parsed = std::strtol(envPort, nullptr, 10);
            if (parsed >= 1 && parsed <= 65535) {
                port = static_cast<uint16_t>(parsed);
            }
        }
        return PosixHttpTransport(std::move(host), port);
    }();
    static SidecarClient instance(&defaultTransport);
    return instance;
}

} // namespace wydm
