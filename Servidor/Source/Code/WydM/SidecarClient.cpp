#include "WydM/SidecarClient.h"

#include <arpa/inet.h>
#include <cstdlib>
#include <cstring>
#include <netdb.h>
#include <sstream>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace wydm {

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

        if (connect(fd, rp->ai_addr, rp->ai_addrlen) == 0) {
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
        ssize_t n = send(fd, payload.data() + sentTotal, payload.size() - sentTotal, 0);
        if (n <= 0) {
            close(fd);
            resp.error = "send failed";
            return resp;
        }
        sentTotal += static_cast<size_t>(n);
    }

    std::string rawResp;
    char buf[1024];
    for (;;) {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) {
            break;
        }
        rawResp.append(buf, static_cast<size_t>(n));
        if (rawResp.size() > 65536) {
            break;
        }
    }
    close(fd);

    size_t firstSpace = rawResp.find(' ');
    if (firstSpace != std::string::npos && firstSpace + 4 <= rawResp.size()) {
        resp.statusCode = std::atoi(rawResp.c_str() + firstSpace + 1);
    }
    size_t bodyPos = rawResp.find("\r\n\r\n");
    if (bodyPos != std::string::npos) {
        resp.body = rawResp.substr(bodyPos + 4);
    }
    return resp;
}

SidecarClient::SidecarClient(ISidecarTransport* transport) : transport_(transport) {}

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
                if (c >= 0x20 && c < 0x7F) {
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
    if (transport_ == nullptr || payload.seasonId.empty() || payload.accountId <= 0) {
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

SidecarClient& SidecarClient::DefaultClient() {
    static PosixHttpTransport defaultTransport = []() {
        const char* envHost = std::getenv("OPENWYD_SIDECAR_HOST");
        const char* envPort = std::getenv("OPENWYD_SIDECAR_PORT");
        std::string host = (envHost && envHost[0] != '\0') ? envHost : "127.0.0.1";
        uint16_t port = (envPort && envPort[0] != '\0') ? static_cast<uint16_t>(std::atoi(envPort)) : 7515;
        return PosixHttpTransport(std::move(host), port);
    }();
    static SidecarClient instance(&defaultTransport);
    return instance;
}

} // namespace wydm
