#include "WydM/SidecarClient.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <netdb.h>
#include <sstream>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace wydm {

namespace {

constexpr size_t kMaxHydratedQueueSize = 2048;
constexpr int kMaxJsonDepth = 32;

struct JsonValue {
    enum class Type { Null, Bool, Int, Double, String, Array, Object };

    Type type = Type::Null;
    bool boolVal = false;
    int64_t intVal = 0;
    double doubleVal = 0.0;
    std::string strVal;
    std::vector<JsonValue> arrayVal;
    std::vector<std::pair<std::string, JsonValue>> objectVal;

    const JsonValue* Find(const char* key) const {
        if (type != Type::Object) {
            return nullptr;
        }
        for (const auto& kv : objectVal) {
            if (kv.first == key) {
                return &kv.second;
            }
        }
        return nullptr;
    }

    bool AsInt64(int64_t& out) const {
        if (type == Type::Int) {
            out = intVal;
            return true;
        }
        return false;
    }

    bool AsDouble(double& out) const {
        if (type == Type::Double) {
            out = doubleVal;
            return true;
        }
        if (type == Type::Int) {
            out = static_cast<double>(intVal);
            return true;
        }
        return false;
    }

    bool AsBool(bool& out) const {
        if (type == Type::Bool) {
            out = boolVal;
            return true;
        }
        return false;
    }

    bool AsString(std::string& out) const {
        if (type == Type::String) {
            out = strVal;
            return true;
        }
        return false;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& input) : s_(input) {}

    bool Parse(JsonValue& out) {
        SkipWhitespace();
        if (!ParseValue(out, 0)) {
            return false;
        }
        SkipWhitespace();
        return pos_ == s_.size();
    }

private:
    void SkipWhitespace() {
        while (pos_ < s_.size()) {
            unsigned char c = static_cast<unsigned char>(s_[pos_]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool ParseValue(JsonValue& out, int depth) {
        if (depth > kMaxJsonDepth) {
            return false;
        }
        SkipWhitespace();
        if (pos_ >= s_.size()) {
            return false;
        }
        char c = s_[pos_];
        if (c == '{') {
            return ParseObject(out, depth + 1);
        }
        if (c == '[') {
            return ParseArray(out, depth + 1);
        }
        if (c == '"') {
            out = JsonValue{};
            out.type = JsonValue::Type::String;
            return ParseString(out.strVal);
        }
        if (c == 't' && s_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out = JsonValue{};
            out.type = JsonValue::Type::Bool;
            out.boolVal = true;
            return true;
        }
        if (c == 'f' && s_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out = JsonValue{};
            out.type = JsonValue::Type::Bool;
            out.boolVal = false;
            return true;
        }
        if (c == 'n' && s_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out = JsonValue{};
            out.type = JsonValue::Type::Null;
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return ParseNumber(out);
        }
        return false;
    }

    bool ParseObject(JsonValue& out, int depth) {
        out = JsonValue{};
        out.type = JsonValue::Type::Object;
        ++pos_; // consume '{'
        SkipWhitespace();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return true;
        }
        for (;;) {
            SkipWhitespace();
            if (pos_ >= s_.size() || s_[pos_] != '"') {
                return false;
            }
            std::string key;
            if (!ParseString(key)) {
                return false;
            }
            SkipWhitespace();
            if (pos_ >= s_.size() || s_[pos_] != ':') {
                return false;
            }
            ++pos_;
            JsonValue val;
            if (!ParseValue(val, depth)) {
                return false;
            }
            out.objectVal.emplace_back(std::move(key), std::move(val));
            SkipWhitespace();
            if (pos_ >= s_.size()) {
                return false;
            }
            if (s_[pos_] == '}') {
                ++pos_;
                return true;
            }
            if (s_[pos_] != ',') {
                return false;
            }
            ++pos_;
        }
    }

    bool ParseArray(JsonValue& out, int depth) {
        out = JsonValue{};
        out.type = JsonValue::Type::Array;
        ++pos_; // consume '['
        SkipWhitespace();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return true;
        }
        for (;;) {
            JsonValue elem;
            if (!ParseValue(elem, depth)) {
                return false;
            }
            out.arrayVal.push_back(std::move(elem));
            SkipWhitespace();
            if (pos_ >= s_.size()) {
                return false;
            }
            if (s_[pos_] == ']') {
                ++pos_;
                return true;
            }
            if (s_[pos_] != ',') {
                return false;
            }
            ++pos_;
        }
    }

    bool ParseString(std::string& out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') {
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= s_.size()) {
                    return false;
                }
                char esc = s_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4 > s_.size()) {
                            return false;
                        }
                        unsigned int codepoint = 0;
                        for (int i = 0; i < 4; ++i) {
                            char h = s_[pos_++];
                            codepoint <<= 4;
                            if (h >= '0' && h <= '9') {
                                codepoint |= static_cast<unsigned int>(h - '0');
                            } else if (h >= 'a' && h <= 'f') {
                                codepoint |= static_cast<unsigned int>(10 + (h - 'a'));
                            } else if (h >= 'A' && h <= 'F') {
                                codepoint |= static_cast<unsigned int>(10 + (h - 'A'));
                            } else {
                                return false;
                            }
                        }
                        if (codepoint <= 0x7Fu) {
                            out.push_back(static_cast<char>(codepoint));
                        } else if (codepoint <= 0x7FFu) {
                            out.push_back(static_cast<char>(0xC0u | (codepoint >> 6)));
                            out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
                        } else {
                            out.push_back(static_cast<char>(0xE0u | (codepoint >> 12)));
                            out.push_back(static_cast<char>(0x80u | ((codepoint >> 6) & 0x3Fu)));
                            out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
                        }
                        break;
                    }
                    default:
                        return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ParseNumber(JsonValue& out) {
        size_t start = pos_;
        if (s_[pos_] == '-') {
            ++pos_;
        }
        if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
            return false;
        }
        if (s_[pos_] == '0') {
            ++pos_;
        } else {
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                ++pos_;
            }
        }
        bool isFloat = false;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            isFloat = true;
            ++pos_;
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                return false;
            }
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                ++pos_;
            }
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            isFloat = true;
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) {
                ++pos_;
            }
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                return false;
            }
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                ++pos_;
            }
        }

        std::string token = s_.substr(start, pos_ - start);
        out = JsonValue{};
        if (!isFloat) {
            errno = 0;
            char* endPtr = nullptr;
            long long parsed = std::strtoll(token.c_str(), &endPtr, 10);
            if (errno == 0 && endPtr != nullptr && *endPtr == '\0') {
                out.type = JsonValue::Type::Int;
                out.intVal = static_cast<int64_t>(parsed);
                return true;
            }
        }
        errno = 0;
        char* endPtr = nullptr;
        double parsed = std::strtod(token.c_str(), &endPtr);
        if (errno != 0 || endPtr == nullptr || *endPtr != '\0') {
            return false;
        }
        out.type = JsonValue::Type::Double;
        out.doubleVal = parsed;
        return true;
    }

    const std::string& s_;
    size_t pos_ = 0;
};

uint32_t ParseSeasonIdNumber(const std::string& raw) {
    if (raw.empty()) {
        return 1;
    }
    const char* digits = raw.c_str();
    if (raw.rfind("season-", 0) == 0) {
        digits += 7;
    }
    if (*digits == '\0') {
        return 1;
    }
    errno = 0;
    char* endPtr = nullptr;
    unsigned long parsed = std::strtoul(digits, &endPtr, 10);
    if (errno != 0 || endPtr == nullptr || *endPtr != '\0' || parsed == 0 ||
        parsed > std::numeric_limits<uint32_t>::max()) {
        return 1;
    }
    return static_cast<uint32_t>(parsed);
}

void ApplyClaimedRewardToken(const std::string& token,
                             uint64_t& freeBitmap,
                             uint64_t& premiumBitmap) {
    bool isPremium = false;
    const char* tierStr = nullptr;
    if (token.rfind("free:", 0) == 0) {
        isPremium = false;
        tierStr = token.c_str() + 5;
    } else if (token.rfind("premium:", 0) == 0) {
        isPremium = true;
        tierStr = token.c_str() + 8;
    } else {
        return;
    }
    if (*tierStr == '\0') {
        return;
    }
    errno = 0;
    char* endPtr = nullptr;
    unsigned long tier = std::strtoul(tierStr, &endPtr, 10);
    if (errno != 0 || endPtr == nullptr || *endPtr != '\0' || tier == 0 || tier > 60) {
        return;
    }
    const uint64_t mask = uint64_t{1} << (tier - 1);
    if (isPremium) {
        premiumBitmap |= mask;
    } else {
        freeBitmap |= mask;
    }
}

bool HasChunkedTransferEncoding(const std::string& headers) {
    std::string lower;
    lower.reserve(headers.size());
    for (unsigned char c : headers) {
        lower.push_back(static_cast<char>(std::tolower(c)));
    }
    size_t pos = lower.find("transfer-encoding:");
    if (pos == std::string::npos) {
        return false;
    }
    size_t lineEnd = lower.find("\r\n", pos);
    std::string line = (lineEnd == std::string::npos) ? lower.substr(pos) : lower.substr(pos, lineEnd - pos);
    return line.find("chunked") != std::string::npos;
}

} // namespace

std::string SidecarClient::DecodeChunkedBody(const std::string& body) {
    std::string out;
    size_t pos = 0;
    while (pos < body.size()) {
        size_t lineEnd = body.find("\r\n", pos);
        if (lineEnd == std::string::npos) {
            break;
        }
        std::string sizeToken = body.substr(pos, lineEnd - pos);
        size_t semi = sizeToken.find(';');
        if (semi != std::string::npos) {
            sizeToken.resize(semi);
        }
        size_t first = 0;
        while (first < sizeToken.size() && (sizeToken[first] == ' ' || sizeToken[first] == '\t')) {
            ++first;
        }
        if (first >= sizeToken.size() || !std::isxdigit(static_cast<unsigned char>(sizeToken[first]))) {
            break;
        }
        errno = 0;
        char* endPtr = nullptr;
        unsigned long chunkLen = std::strtoul(sizeToken.c_str() + first, &endPtr, 16);
        if (errno == ERANGE || endPtr == sizeToken.c_str() + first) {
            break;
        }
        pos = lineEnd + 2;
        if (chunkLen == 0) {
            break;
        }
        if (chunkLen > body.size() - pos) {
            out.append(body, pos, body.size() - pos);
            break;
        }
        out.append(body, pos, static_cast<size_t>(chunkLen));
        pos += static_cast<size_t>(chunkLen);
        if (pos + 2 <= body.size() && body[pos] == '\r' && body[pos + 1] == '\n') {
            pos += 2;
        }
    }
    return out;
}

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
         << "Host: " << host_ << ":" << port_ << "\r\n";
    if (!req.body.empty() || req.method != "GET") {
        wire << "Content-Type: application/json\r\n"
             << "Content-Length: " << req.body.size() << "\r\n";
    }
    wire << "Connection: close\r\n\r\n"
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
        std::string headers = rawResp.substr(0, bodyPos);
        std::string body = rawResp.substr(bodyPos + 4);
        if (HasChunkedTransferEncoding(headers)) {
            resp.body = SidecarClient::DecodeChunkedBody(body);
        } else {
            resp.body = std::move(body);
        }
    }
    return resp;
}

SidecarClient::SidecarClient(ISidecarTransport* transport) : transport_(transport) {}

SidecarClient::~SidecarClient() = default;

AsyncSidecarDispatcher& SidecarClient::Dispatcher() {
    std::lock_guard<std::mutex> lock(dispatcherMu_);
    if (!dispatcher_) {
        dispatcher_ = std::make_unique<AsyncSidecarDispatcher>(1024);
    }
    return *dispatcher_;
}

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
         << (payload.premiumUnlocked ? "true" : "false")
         << "},\"mission_caps\":{\"mission_day_key\":" << payload.missionDayKey
         << ",\"daily_mission_points\":[";
    for (size_t i = 0; i < payload.dailyMissionPoints.size(); ++i) {
        if (i > 0) {
            json << ",";
        }
        json << payload.dailyMissionPoints[i];
    }
    json << "],\"mission_week_key\":" << payload.missionWeekKey
         << ",\"weekly_points_awarded\":" << payload.weeklyPointsAwarded << "}}";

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

bool SidecarClient::ParseActiveSeasonJson(const std::string& json, ActiveSeasonPayload& out) {
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root) || root.type != JsonValue::Type::Object) {
        return false;
    }

    ActiveSeasonPayload parsed{};
    const JsonValue* sidVal = root.Find("season_id");
    int64_t sid = 0;
    if (sidVal == nullptr || !sidVal->AsInt64(sid) || sid <= 0 ||
        sid > static_cast<int64_t>(std::numeric_limits<uint32_t>::max())) {
        return false;
    }
    parsed.seasonId = static_cast<uint32_t>(sid);

    if (const JsonValue* nameVal = root.Find("name")) {
        (void)nameVal->AsString(parsed.name);
    }
    if (const JsonValue* activeVal = root.Find("active")) {
        if (!activeVal->AsBool(parsed.active)) {
            return false;
        }
    } else {
        parsed.active = true;
    }
    if (const JsonValue* defaultVal = root.Find("default")) {
        (void)defaultVal->AsBool(parsed.isDefault);
    }

    if (const JsonValue* cfgVal = root.Find("config_json");
        cfgVal != nullptr && cfgVal->type == JsonValue::Type::Object) {
        if (const JsonValue* pptVal = cfgVal->Find("points_per_tier")) {
            int64_t ppt = 0;
            if (pptVal->AsInt64(ppt) && ppt > 0) {
                parsed.pointsPerTier = ppt;
            }
        }
        if (const JsonValue* mtVal = cfgVal->Find("max_tier")) {
            int64_t mt = 0;
            if (mtVal->AsInt64(mt) && mt >= 1 && mt <= 60) {
                parsed.maxTier = static_cast<uint16_t>(mt);
            }
        }
    }

    out = std::move(parsed);
    return true;
}

ActiveSeasonResult SidecarClient::GetActiveSeason() {
    ActiveSeasonResult result{};
    if (transport_ == nullptr) {
        result.error = "invalid transport";
        return result;
    }

    SidecarHttpResponse resp = transport_->Send(SidecarHttpRequest{"GET", "/v1/seasons/active", ""});
    result.statusCode = resp.statusCode;
    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        result.error = resp.error.empty() ? "get active season http error" : resp.error;
        return result;
    }
    if (!ParseActiveSeasonJson(resp.body, result.season)) {
        result.error = "failed to parse active season json";
        return result;
    }
    result.ok = true;
    return result;
}

bool SidecarClient::ParseKefraStateJson(const std::string& json, KefraStatePayload& out) {
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root) || root.type != JsonValue::Type::Object) {
        return false;
    }

    KefraStatePayload parsed{};
    if (const JsonValue* deadVal = root.Find("is_dead")) {
        if (!deadVal->AsBool(parsed.isDead)) {
            return false;
        }
    }
    if (const JsonValue* killedVal = root.Find("killed_at_epoch")) {
        int64_t v = 0;
        if (killedVal->AsInt64(v) && v >= 0) {
            parsed.killedAtEpoch = v;
        }
    }
    if (const JsonValue* resetVal = root.Find("reset_at_epoch")) {
        int64_t v = 0;
        if (resetVal->AsInt64(v) && v >= 0) {
            parsed.resetAtEpoch = v;
        }
    }
    if (const JsonValue* buffExpVal = root.Find("buff_expires_epoch")) {
        int64_t v = 0;
        if (buffExpVal->AsInt64(v) && v >= 0) {
            parsed.buffExpiresEpoch = v;
        }
    }
    if (const JsonValue* guildVal = root.Find("killer_guild_id")) {
        int64_t v = 0;
        if (guildVal->AsInt64(v) && v >= 0 && v <= std::numeric_limits<int32_t>::max()) {
            parsed.killerGuildId = static_cast<int32_t>(v);
        }
    }
    if (const JsonValue* buffVal = root.Find("buff_active")) {
        (void)buffVal->AsBool(parsed.buffActive);
    }

    out = parsed;
    return true;
}

KefraStateResult SidecarClient::GetKefraState() {
    KefraStateResult result{};
    if (transport_ == nullptr) {
        result.error = "invalid transport";
        return result;
    }

    SidecarHttpResponse resp = transport_->Send(SidecarHttpRequest{"GET", "/v1/world/kefra", ""});
    result.statusCode = resp.statusCode;
    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        result.error = resp.error.empty() ? "get kefra state http error" : resp.error;
        return result;
    }
    if (!ParseKefraStateJson(resp.body, result.state)) {
        result.error = "failed to parse kefra state json";
        return result;
    }
    result.ok = true;
    return result;
}

SidecarResult SidecarClient::PutKefraState(const KefraStatePayload& payload) {
    SidecarResult result{};
    if (transport_ == nullptr || payload.killedAtEpoch < 0 || payload.resetAtEpoch < 0 ||
        payload.buffExpiresEpoch < 0 || payload.killerGuildId < 0) {
        result.error = "invalid kefra state payload";
        return result;
    }

    std::ostringstream json;
    json << "{\"is_dead\":" << (payload.isDead ? "true" : "false")
         << ",\"killed_at_epoch\":" << payload.killedAtEpoch
         << ",\"reset_at_epoch\":" << payload.resetAtEpoch
         << ",\"buff_expires_epoch\":" << payload.buffExpiresEpoch
         << ",\"killer_guild_id\":" << payload.killerGuildId
         << ",\"buff_active\":" << (payload.buffActive ? "true" : "false") << "}";

    SidecarHttpResponse resp = transport_->Send(SidecarHttpRequest{"PUT", "/v1/world/kefra", json.str()});
    result.statusCode = resp.statusCode;
    result.ok = (resp.statusCode >= 200 && resp.statusCode < 300);
    result.error = resp.error;
    return result;
}

SidecarResult SidecarClient::RecordRoyalArenaResult(const RoyalArenaResultPayload& payload) {
    SidecarResult result{};
    if (transport_ == nullptr || payload.matchId.empty() || payload.winnerCharacterId < 0 ||
        payload.participantCount < 0 || payload.durationSec < 0) {
        result.error = "invalid royal arena result payload";
        return result;
    }

    std::ostringstream json;
    json << "{\"match_id\":\"" << EscapeJson(payload.matchId) << "\""
         << ",\"winner_character_id\":" << payload.winnerCharacterId
         << ",\"participant_count\":" << payload.participantCount
         << ",\"duration_sec\":" << payload.durationSec
         << ",\"rewards_json\":{\"winner_team\":" << payload.winnerTeam
         << ",\"team_a_score\":" << payload.teamAScore
         << ",\"team_b_score\":" << payload.teamBScore
         << ",\"mvp_player_id\":" << payload.mvpPlayerId << "}}";

    SidecarHttpResponse resp = transport_->Send(
        SidecarHttpRequest{"POST", "/v1/world/royal-arena/results", json.str()});
    result.statusCode = resp.statusCode;
    result.duplicateConflict = (resp.statusCode == 409);
    result.ok = (resp.statusCode >= 200 && resp.statusCode < 300);
    result.error = resp.error;
    return result;
}

std::string SidecarClient::UrlEncode(const std::string& input) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char c : input) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0Fu]);
            out.push_back(kHex[c & 0x0Fu]);
        }
    }
    return out;
}

bool SidecarClient::ParseHydratedSessionJson(const std::string& json, HydratedSessionData& out) {
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root) || root.type != JsonValue::Type::Object) {
        return false;
    }

    HydratedSessionData parsed{};
    const JsonValue* accVal = root.Find("account_id");
    const JsonValue* charVal = root.Find("character_id");
    if (accVal == nullptr || charVal == nullptr ||
        !accVal->AsInt64(parsed.accountId) || !charVal->AsInt64(parsed.characterId) ||
        parsed.accountId <= 0 || parsed.characterId <= 0) {
        return false;
    }

    if (const JsonValue* pityVal = root.Find("pity_counter")) {
        int64_t pity = 0;
        if (pityVal->AsInt64(pity) && pity >= 0 && pity <= std::numeric_limits<int32_t>::max()) {
            parsed.pityCounter = static_cast<int32_t>(pity);
        }
    }

    if (const JsonValue* presetsVal = root.Find("presets");
        presetsVal != nullptr && presetsVal->type == JsonValue::Type::Array) {
        for (const auto& item : presetsVal->arrayVal) {
            if (item.type != JsonValue::Type::Object) {
                continue;
            }
            SkillPresetSyncPayload preset{};
            int64_t idx = -1;
            if (const JsonValue* idxVal = item.Find("preset_index")) {
                if (!idxVal->AsInt64(idx) || idx < 0 || idx > std::numeric_limits<int16_t>::max()) {
                    continue;
                }
                preset.presetIndex = static_cast<int16_t>(idx);
            } else {
                continue;
            }
            if (const JsonValue* nameVal = item.Find("name")) {
                (void)nameVal->AsString(preset.name);
            }
            if (const JsonValue* activeVal = item.Find("is_active")) {
                (void)activeVal->AsBool(preset.isActive);
            }
            if (const JsonValue* slotsVal = item.Find("hotbar_slots");
                slotsVal != nullptr && slotsVal->type == JsonValue::Type::Array) {
                preset.hotbarSlots.reserve(slotsVal->arrayVal.size());
                for (const auto& slotElem : slotsVal->arrayVal) {
                    int64_t slotId = -1;
                    if (slotElem.AsInt64(slotId) &&
                        slotId >= std::numeric_limits<int32_t>::min() &&
                        slotId <= std::numeric_limits<int32_t>::max()) {
                        preset.hotbarSlots.push_back(static_cast<int32_t>(slotId));
                    }
                }
            }
            parsed.presets.push_back(std::move(preset));
        }
    }

    if (const JsonValue* seasonVal = root.Find("season_progress");
        seasonVal != nullptr && seasonVal->type == JsonValue::Type::Object) {
        if (const JsonValue* sidVal = seasonVal->Find("season_id")) {
            std::string sidStr;
            if (sidVal->AsString(sidStr)) {
                parsed.seasonId = ParseSeasonIdNumber(sidStr);
            }
        }
        if (const JsonValue* ptsVal = seasonVal->Find("points")) {
            int64_t pts = 0;
            if (ptsVal->AsInt64(pts) && pts >= 0) {
                parsed.seasonPoints = pts;
            }
        }
        if (const JsonValue* tierVal = seasonVal->Find("tier")) {
            int64_t t = 0;
            if (tierVal->AsInt64(t) && t >= 0 && t <= std::numeric_limits<uint16_t>::max()) {
                parsed.seasonTier = static_cast<uint16_t>(t);
            }
        }
        if (const JsonValue* rewardsVal = seasonVal->Find("claimed_rewards");
            rewardsVal != nullptr && rewardsVal->type == JsonValue::Type::Array) {
            for (const auto& rw : rewardsVal->arrayVal) {
                std::string token;
                if (rw.AsString(token)) {
                    ApplyClaimedRewardToken(token, parsed.freeClaimedBitmap, parsed.premiumClaimedBitmap);
                    parsed.claimedRewards.push_back(std::move(token));
                }
            }
        }
        if (const JsonValue* extraVal = seasonVal->Find("extra_data");
            extraVal != nullptr && extraVal->type == JsonValue::Type::Object) {
            if (const JsonValue* premVal = extraVal->Find("premium_unlocked")) {
                (void)premVal->AsBool(parsed.seasonPremiumUnlocked);
            }
        }
        if (const JsonValue* capsVal = seasonVal->Find("mission_caps");
            capsVal != nullptr && capsVal->type == JsonValue::Type::Object) {
            if (const JsonValue* dayVal = capsVal->Find("mission_day_key")) {
                int64_t v = 0;
                if (dayVal->AsInt64(v) && v >= 0 && v <= std::numeric_limits<int32_t>::max()) {
                    parsed.missionDayKey = static_cast<int32_t>(v);
                }
            }
            if (const JsonValue* dailyVal = capsVal->Find("daily_mission_points");
                dailyVal != nullptr && dailyVal->type == JsonValue::Type::Array) {
                const size_t count = std::min(dailyVal->arrayVal.size(), parsed.dailyMissionPoints.size());
                for (size_t i = 0; i < count; ++i) {
                    int64_t v = 0;
                    if (dailyVal->arrayVal[i].AsInt64(v) && v >= 0 && v <= std::numeric_limits<int32_t>::max()) {
                        parsed.dailyMissionPoints[i] = static_cast<int32_t>(v);
                    }
                }
            }
            if (const JsonValue* weekVal = capsVal->Find("mission_week_key")) {
                int64_t v = 0;
                if (weekVal->AsInt64(v) && v >= 0 && v <= std::numeric_limits<int32_t>::max()) {
                    parsed.missionWeekKey = static_cast<int32_t>(v);
                }
            }
            if (const JsonValue* weeklyVal = capsVal->Find("weekly_points_awarded")) {
                int64_t v = 0;
                if (weeklyVal->AsInt64(v) && v >= 0 && v <= std::numeric_limits<int32_t>::max()) {
                    parsed.weeklyPointsAwarded = static_cast<int32_t>(v);
                }
            }
        }
    }

    out = std::move(parsed);
    return true;
}

HydratedSessionResult SidecarClient::ResolveSession(int conn,
                                                    uint64_t generation,
                                                    const std::string& accountName,
                                                    int slot,
                                                    const std::string& seasonId) {
    HydratedSessionResult result{};
    result.conn = conn;
    result.generation = generation;

    const std::string effectiveSeasonId = seasonId.empty() ? "season-1" : seasonId;
    if (transport_ == nullptr || accountName.empty() || slot < 0 || slot >= 4 ||
        !IsValidSeasonIdToken(effectiveSeasonId)) {
        result.error = "invalid resolve session arguments";
        return result;
    }

    std::string path = "/v1/sessions/resolve?account=" + UrlEncode(accountName) +
                       "&slot=" + std::to_string(slot) +
                       "&season_id=" + UrlEncode(effectiveSeasonId);
    SidecarHttpResponse resp = transport_->Send(SidecarHttpRequest{"GET", std::move(path), ""});
    result.statusCode = resp.statusCode;
    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        result.error = resp.error.empty() ? "resolve session http error" : resp.error;
        return result;
    }
    if (!ParseHydratedSessionJson(resp.body, result.data)) {
        result.error = "failed to parse resolve session json";
        return result;
    }
    result.ok = true;
    return result;
}

void SidecarClient::SyncSkillPresetAsync(int64_t characterId, SkillPresetSyncPayload payload) {
    if (characterId <= 0 || transport_ == nullptr) {
        return;
    }
    Dispatcher().Enqueue([this, characterId, p = std::move(payload)]() {
        (void)this->SyncSkillPreset(characterId, p);
    });
}

void SidecarClient::SyncSeasonProgressAsync(SeasonProgressSyncPayload payload) {
    if (!IsValidSeasonIdToken(payload.seasonId) || payload.accountId <= 0 || transport_ == nullptr) {
        return;
    }
    Dispatcher().Enqueue([this, p = std::move(payload)]() {
        (void)this->SyncSeasonProgress(p);
    });
}

void SidecarClient::PutKefraStateAsync(KefraStatePayload payload) {
    if (transport_ == nullptr || payload.killedAtEpoch < 0 || payload.resetAtEpoch < 0 ||
        payload.buffExpiresEpoch < 0 || payload.killerGuildId < 0) {
        return;
    }
    Dispatcher().Enqueue([this, p = std::move(payload)]() {
        (void)this->PutKefraState(p);
    });
}

void SidecarClient::RecordRoyalArenaResultAsync(RoyalArenaResultPayload payload) {
    if (transport_ == nullptr || payload.matchId.empty() || payload.winnerCharacterId < 0 ||
        payload.participantCount < 0 || payload.durationSec < 0) {
        return;
    }
    Dispatcher().Enqueue([this, p = std::move(payload)]() {
        (void)this->RecordRoyalArenaResult(p);
    });
}

void SidecarClient::ResolveSessionAsync(int conn,
                                        uint64_t generation,
                                        std::string accountName,
                                        int slot,
                                        std::string seasonId) {
    if (transport_ == nullptr || conn <= 0 || generation == 0 || accountName.empty() || slot < 0 || slot >= 4) {
        return;
    }
    std::string effectiveSeason = seasonId.empty() ? "season-1" : std::move(seasonId);
    if (!IsValidSeasonIdToken(effectiveSeason)) {
        return;
    }
    Dispatcher().Enqueue([this, conn, generation, acct = std::move(accountName), slot, sid = std::move(effectiveSeason)]() {
        HydratedSessionResult res = this->ResolveSession(conn, generation, acct, slot, sid);
        std::lock_guard<std::mutex> lock(this->hydratedMu_);
        if (this->hydratedQueue_.size() >= kMaxHydratedQueueSize) {
            this->hydratedQueue_.pop_front();
        }
        this->hydratedQueue_.push_back(std::move(res));
    });
}

std::vector<HydratedSessionResult> SidecarClient::DrainHydratedSessions() {
    std::vector<HydratedSessionResult> out;
    std::lock_guard<std::mutex> lock(hydratedMu_);
    out.reserve(hydratedQueue_.size());
    while (!hydratedQueue_.empty()) {
        out.push_back(std::move(hydratedQueue_.front()));
        hydratedQueue_.pop_front();
    }
    return out;
}

namespace {

bool ParseQuestStateViewObject(const JsonValue& obj, QuestStatePayload& out) {
    if (obj.type != JsonValue::Type::Object) {
        return false;
    }
    QuestStatePayload parsed{};
    int64_t v = 0;
    if (const JsonValue* qid = obj.Find("quest_id"); qid != nullptr && qid->AsInt64(v) && v > 0) {
        parsed.hasActive = true;
        parsed.questId = static_cast<int32_t>(v);
    } else {
        return false;
    }
    if (const JsonValue* title = obj.Find("title_zh")) {
        (void)title->AsString(parsed.titleZh);
    }
    if (const JsonValue* otype = obj.Find("objective_type_code"); otype != nullptr && otype->AsInt64(v)) {
        parsed.objectiveTypeCode = static_cast<uint8_t>(v & 0xFF);
    }
    if (const JsonValue* scode = obj.Find("status_code"); scode != nullptr && scode->AsInt64(v)) {
        parsed.statusCode = static_cast<uint8_t>(v & 0xFF);
    }
    if (const JsonValue* prog = obj.Find("progress_count"); prog != nullptr && prog->AsInt64(v)) {
        parsed.progressCount = static_cast<int32_t>(v);
    }
    if (const JsonValue* tc = obj.Find("target_count"); tc != nullptr && tc->AsInt64(v)) {
        parsed.targetCount = static_cast<int32_t>(v);
    }
    if (const JsonValue* tx = obj.Find("target_x"); tx != nullptr && tx->AsInt64(v)) {
        parsed.targetX = static_cast<int32_t>(v);
    }
    if (const JsonValue* ty = obj.Find("target_y"); ty != nullptr && ty->AsInt64(v)) {
        parsed.targetY = static_cast<int32_t>(v);
    }
    if (const JsonValue* wa = obj.Find("warp_allowed")) {
        (void)wa->AsBool(parsed.warpAllowed);
    }
    if (const JsonValue* re = obj.Find("reward_exp"); re != nullptr && re->AsInt64(v) && v >= 0) {
        parsed.rewardExp = static_cast<uint32_t>(v);
    }
    if (const JsonValue* rg = obj.Find("reward_gold"); rg != nullptr && rg->AsInt64(v) && v >= 0) {
        parsed.rewardGold = static_cast<uint32_t>(v);
    }
    if (const JsonValue* rid = obj.Find("reward_item_id"); rid != nullptr && rid->AsInt64(v) && v >= 0) {
        parsed.rewardItemId = static_cast<uint16_t>(v);
    }
    if (const JsonValue* rqty = obj.Find("reward_item_qty"); rqty != nullptr && rqty->AsInt64(v) && v >= 0) {
        parsed.rewardItemQty = static_cast<uint16_t>(v);
    }
    out = std::move(parsed);
    return true;
}

} // namespace

QuestStateResult SidecarClient::GetQuestState(int64_t characterId) {
    QuestStateResult result{};
    if (transport_ == nullptr || characterId <= 0) {
        result.error = "invalid transport or character id";
        return result;
    }
    SidecarHttpRequest req{"GET", "/internal/wydm/quest/" + std::to_string(characterId), ""};
    SidecarHttpResponse resp = transport_->Send(req);
    result.statusCode = resp.statusCode;
    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        result.error = resp.error.empty() ? "get quest state http error" : resp.error;
        return result;
    }
    JsonValue root;
    JsonParser parser(resp.body);
    if (!parser.Parse(root) || root.type != JsonValue::Type::Object) {
        result.error = "invalid quest state json";
        return result;
    }
    int64_t completedCount = 0;
    if (const JsonValue* cc = root.Find("completed_count")) {
        (void)cc->AsInt64(completedCount);
    }
    if (const JsonValue* aq = root.Find("active_quest"); aq != nullptr && aq->type == JsonValue::Type::Object) {
        (void)ParseQuestStateViewObject(*aq, result.state);
    }
    result.state.completedCount = static_cast<int32_t>(completedCount);
    result.ok = true;
    return result;
}

QuestStateResult SidecarClient::PostQuestEvent(int64_t characterId,
                                               const std::string& eventType,
                                               int32_t delta,
                                               int32_t value) {
    QuestStateResult result{};
    if (transport_ == nullptr || characterId <= 0 || eventType.empty()) {
        result.error = "invalid quest event request";
        return result;
    }
    std::ostringstream json;
    json << "{\"event_type\":\"" << EscapeJson(eventType) << "\""
         << ",\"delta\":" << delta
         << ",\"value\":" << value << "}";
    SidecarHttpRequest req{
        "POST",
        "/internal/wydm/quest/" + std::to_string(characterId) + "/event",
        json.str(),
    };
    SidecarHttpResponse resp = transport_->Send(req);
    result.statusCode = resp.statusCode;
    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        result.error = resp.error.empty() ? "post quest event http error" : resp.error;
        return result;
    }
    JsonValue root;
    JsonParser parser(resp.body);
    if (!parser.Parse(root) || root.type != JsonValue::Type::Object) {
        result.error = "invalid quest event json";
        return result;
    }
    if (const JsonValue* adv = root.Find("advanced")) {
        (void)adv->AsBool(result.advanced);
    }
    int64_t completedCount = 0;
    if (const JsonValue* cc = root.Find("completed_count")) {
        (void)cc->AsInt64(completedCount);
    }
    if (const JsonValue* aq = root.Find("active_quest"); aq != nullptr && aq->type == JsonValue::Type::Object) {
        (void)ParseQuestStateViewObject(*aq, result.state);
    }
    result.state.completedCount = static_cast<int32_t>(completedCount);
    result.ok = true;
    return result;
}

QuestClaimResult SidecarClient::ClaimQuestReward(int64_t characterId, int32_t questId) {
    QuestClaimResult result{};
    if (transport_ == nullptr || characterId <= 0 || questId <= 0) {
        result.error = "invalid quest claim request";
        return result;
    }
    std::ostringstream json;
    json << "{\"quest_id\":" << questId << "}";
    SidecarHttpRequest req{
        "POST",
        "/internal/wydm/quest/" + std::to_string(characterId) + "/claim",
        json.str(),
    };
    SidecarHttpResponse resp = transport_->Send(req);
    result.statusCode = resp.statusCode;
    if (resp.statusCode == 409) {
        result.alreadyClaimed = true;
        result.ok = false;
        result.error = "quest already claimed";
        return result;
    }
    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        result.error = resp.error.empty() ? "claim quest http error" : resp.error;
        return result;
    }
    JsonValue root;
    JsonParser parser(resp.body);
    if (!parser.Parse(root) || root.type != JsonValue::Type::Object) {
        result.error = "invalid quest claim json";
        return result;
    }
    if (const JsonValue* ac = root.Find("already_claimed")) {
        (void)ac->AsBool(result.alreadyClaimed);
    }
    if (result.alreadyClaimed) {
        result.ok = false;
        return result;
    }
    int64_t v = 0;
    if (const JsonValue* qid = root.Find("quest_id"); qid != nullptr && qid->AsInt64(v)) {
        result.questId = static_cast<int32_t>(v);
    }
    if (const JsonValue* re = root.Find("reward_exp"); re != nullptr && re->AsInt64(v) && v >= 0) {
        result.rewardExp = static_cast<uint32_t>(v);
    }
    if (const JsonValue* rg = root.Find("reward_gold"); rg != nullptr && rg->AsInt64(v) && v >= 0) {
        result.rewardGold = static_cast<uint32_t>(v);
    }
    if (const JsonValue* rid = root.Find("reward_item_id"); rid != nullptr && rid->AsInt64(v) && v >= 0) {
        result.rewardItemId = static_cast<uint16_t>(v);
    }
    if (const JsonValue* rqty = root.Find("reward_item_qty"); rqty != nullptr && rqty->AsInt64(v) && v >= 0) {
        result.rewardItemQty = static_cast<uint16_t>(v);
    }
    if (const JsonValue* nq = root.Find("next_quest"); nq != nullptr && nq->type == JsonValue::Type::Object) {
        (void)ParseQuestStateViewObject(*nq, result.nextQuest);
    }
    result.ok = true;
    return result;
}

QuestWarpResult SidecarClient::RequestQuestWarp(int64_t characterId, int32_t questId) {
    QuestWarpResult result{};
    if (transport_ == nullptr || characterId <= 0 || questId <= 0) {
        result.error = "invalid quest warp request";
        return result;
    }
    std::ostringstream json;
    json << "{\"quest_id\":" << questId << "}";
    SidecarHttpRequest req{
        "POST",
        "/internal/wydm/quest/" + std::to_string(characterId) + "/warp",
        json.str(),
    };
    SidecarHttpResponse resp = transport_->Send(req);
    result.statusCode = resp.statusCode;
    if (resp.statusCode == 403) {
        result.forbidden = true;
        result.error = "quest warp forbidden";
        return result;
    }
    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        result.error = resp.error.empty() ? "quest warp http error" : resp.error;
        return result;
    }
    JsonValue root;
    JsonParser parser(resp.body);
    if (!parser.Parse(root) || root.type != JsonValue::Type::Object) {
        result.error = "invalid quest warp json";
        return result;
    }
    int64_t tx = 0;
    int64_t ty = 0;
    if (const JsonValue* xVal = root.Find("target_x"); xVal == nullptr || !xVal->AsInt64(tx)) {
        result.error = "missing target_x";
        return result;
    }
    if (const JsonValue* yVal = root.Find("target_y"); yVal == nullptr || !yVal->AsInt64(ty)) {
        result.error = "missing target_y";
        return result;
    }
    result.targetX = static_cast<int32_t>(tx);
    result.targetY = static_cast<int32_t>(ty);
    result.ok = true;
    return result;
}

namespace {

bool ParseActiveSeasonObject(const JsonValue& root, ActiveSeasonPayload& out) {
    if (root.type != JsonValue::Type::Object) {
        return false;
    }
    ActiveSeasonPayload parsed{};
    const JsonValue* sidVal = root.Find("season_id");
    int64_t sid = 0;
    if (sidVal == nullptr || !sidVal->AsInt64(sid) || sid <= 0 ||
        sid > static_cast<int64_t>(std::numeric_limits<uint32_t>::max())) {
        return false;
    }
    parsed.seasonId = static_cast<uint32_t>(sid);

    if (const JsonValue* nameVal = root.Find("name")) {
        (void)nameVal->AsString(parsed.name);
    }
    if (const JsonValue* activeVal = root.Find("active")) {
        if (!activeVal->AsBool(parsed.active)) {
            return false;
        }
    } else {
        parsed.active = true;
    }
    if (const JsonValue* defaultVal = root.Find("default")) {
        (void)defaultVal->AsBool(parsed.isDefault);
    }

    if (const JsonValue* cfgVal = root.Find("config_json");
        cfgVal != nullptr && cfgVal->type == JsonValue::Type::Object) {
        if (const JsonValue* pptVal = cfgVal->Find("points_per_tier")) {
            int64_t ppt = 0;
            if (pptVal->AsInt64(ppt) && ppt > 0) {
                parsed.pointsPerTier = ppt;
            }
        }
        if (const JsonValue* mtVal = cfgVal->Find("max_tier")) {
            int64_t mt = 0;
            if (mtVal->AsInt64(mt) && mt >= 1 && mt <= 60) {
                parsed.maxTier = static_cast<uint16_t>(mt);
            }
        }
    }
    out = std::move(parsed);
    return true;
}

} // namespace

bool SidecarClient::ParseLiveOpsRuntimeConfigJson(const std::string& json, LiveOpsRuntimePayload& out) {
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root) || root.type != JsonValue::Type::Object) {
        return false;
    }

    LiveOpsRuntimePayload parsed{};
    int64_t ver = 0;
    if (const JsonValue* verVal = root.Find("config_version"); verVal != nullptr && verVal->AsInt64(ver) && ver >= 0) {
        parsed.configVersion = ver;
    }

    double mult = 1.0;
    if (const JsonValue* expVal = root.Find("exp_multiplier"); expVal != nullptr && expVal->AsDouble(mult)) {
        parsed.expMultiplier = static_cast<float>(mult);
    }
    if (const JsonValue* dropVal = root.Find("drop_multiplier"); dropVal != nullptr && dropVal->AsDouble(mult)) {
        parsed.dropMultiplier = static_cast<float>(mult);
    }

    if (const JsonValue* seasonVal = root.Find("active_season");
        seasonVal != nullptr && seasonVal->type == JsonValue::Type::Object) {
        ActiveSeasonPayload season{};
        if (ParseActiveSeasonObject(*seasonVal, season)) {
            parsed.hasActiveSeason = true;
            parsed.activeSeason = std::move(season);
        }
    }

    if (const JsonValue* annsVal = root.Find("marquee_announcements");
        annsVal != nullptr && annsVal->type == JsonValue::Type::Array) {
        for (const auto& item : annsVal->arrayVal) {
            if (item.type != JsonValue::Type::Object) {
                continue;
            }
            LiveOpsAnnouncementPayload ann{};
            int64_t id = 0;
            if (const JsonValue* idVal = item.Find("id"); idVal != nullptr && idVal->AsInt64(id) && id > 0) {
                ann.id = id;
            } else {
                continue;
            }
            if (const JsonValue* t = item.Find("title")) {
                (void)t->AsString(ann.title);
            }
            if (const JsonValue* b = item.Find("body")) {
                (void)b->AsString(ann.body);
            }
            if (const JsonValue* c = item.Find("category")) {
                (void)c->AsString(ann.category);
            }
            int64_t prio = 0;
            if (const JsonValue* p = item.Find("priority"); p != nullptr && p->AsInt64(prio)) {
                ann.priority = static_cast<int32_t>(prio);
            }
            if (const JsonValue* u = item.Find("updated_at")) {
                (void)u->AsString(ann.updatedAt);
            }
            parsed.marqueeAnnouncements.push_back(std::move(ann));
        }
    }

    out = std::move(parsed);
    return true;
}

LiveOpsRuntimeResult SidecarClient::FetchLiveOpsRuntimeConfig() {
    LiveOpsRuntimeResult result{};
    if (transport_ == nullptr) {
        result.error = "invalid transport";
        return result;
    }
    SidecarHttpResponse resp = transport_->Send(SidecarHttpRequest{"GET", "/internal/wydm/liveops/runtime-config", ""});
    result.statusCode = resp.statusCode;
    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        result.error = resp.error.empty() ? "fetch liveops runtime config http error" : resp.error;
        return result;
    }
    if (!ParseLiveOpsRuntimeConfigJson(resp.body, result.config)) {
        result.error = "invalid liveops runtime config json";
        return result;
    }
    result.ok = true;
    return result;
}

void SidecarClient::FetchLiveOpsRuntimeConfigAsync() {
    bool expected = false;
    if (!runtimeConfigInFlight_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return;
    }
    const bool enqueued = Dispatcher().Enqueue([this]() {
        LiveOpsRuntimeResult res = this->FetchLiveOpsRuntimeConfig();
        {
            std::lock_guard<std::mutex> lock(this->runtimeConfigMu_);
            this->pendingRuntimeConfig_ = std::move(res);
        }
        this->runtimeConfigInFlight_.store(false, std::memory_order_release);
    });
    if (!enqueued) {
        runtimeConfigInFlight_.store(false, std::memory_order_release);
    }
}

std::optional<LiveOpsRuntimeResult> SidecarClient::DrainLiveOpsRuntimeConfig() {
    std::lock_guard<std::mutex> lock(runtimeConfigMu_);
    if (!pendingRuntimeConfig_.has_value()) {
        return std::nullopt;
    }
    auto out = std::move(pendingRuntimeConfig_);
    pendingRuntimeConfig_.reset();
    return out;
}

MailListResult SidecarClient::ListMails(int64_t characterId) {
    MailListResult result{};
    if (transport_ == nullptr || characterId <= 0) {
        result.error = "invalid transport or character id";
        return result;
    }
    SidecarHttpRequest req{"GET", "/internal/wydm/liveops/mail/" + std::to_string(characterId), ""};
    SidecarHttpResponse resp = transport_->Send(req);
    result.statusCode = resp.statusCode;
    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        result.error = resp.error.empty() ? "list mails http error" : resp.error;
        return result;
    }
    JsonValue root;
    JsonParser parser(resp.body);
    if (!parser.Parse(root) || root.type != JsonValue::Type::Object) {
        result.error = "invalid list mails json";
        return result;
    }
    int64_t unread = 0;
    if (const JsonValue* uc = root.Find("unread_count"); uc != nullptr && uc->AsInt64(unread) && unread >= 0) {
        result.unreadCount = static_cast<uint16_t>(std::min<int64_t>(unread, 65535));
    }
    if (const JsonValue* mailsVal = root.Find("mails");
        mailsVal != nullptr && mailsVal->type == JsonValue::Type::Array) {
        for (const auto& m : mailsVal->arrayVal) {
            if (m.type != JsonValue::Type::Object) {
                continue;
            }
            MailItemPayload item{};
            int64_t v = 0;
            if (const JsonValue* idVal = m.Find("mail_id"); idVal != nullptr && idVal->AsInt64(v) && v > 0) {
                item.mailId = static_cast<uint32_t>(v);
            } else {
                continue;
            }
            if (const JsonValue* sc = m.Find("scope")) {
                (void)sc->AsString(item.scope);
            }
            if (const JsonValue* sn = m.Find("sender_name")) {
                (void)sn->AsString(item.senderName);
            }
            if (const JsonValue* t = m.Find("title")) {
                (void)t->AsString(item.title);
            }
            if (const JsonValue* b = m.Find("body")) {
                (void)b->AsString(item.body);
            }
            if (const JsonValue* rd = m.Find("read")) {
                (void)rd->AsBool(item.read);
            }
            if (const JsonValue* cl = m.Find("claimed")) {
                (void)cl->AsBool(item.claimed);
            }
            if (const JsonValue* ha = m.Find("has_attachment")) {
                (void)ha->AsBool(item.hasAttachment);
            }
            if (const JsonValue* re = m.Find("reward_exp"); re != nullptr && re->AsInt64(v) && v >= 0) {
                item.rewardExp = static_cast<uint32_t>(v);
            }
            if (const JsonValue* rg = m.Find("reward_gold"); rg != nullptr && rg->AsInt64(v) && v >= 0) {
                item.rewardGold = static_cast<uint32_t>(v);
            }
            if (const JsonValue* rid = m.Find("reward_item_id"); rid != nullptr && rid->AsInt64(v) && v >= 0) {
                item.rewardItemId = static_cast<uint16_t>(v);
            }
            if (const JsonValue* rqty = m.Find("reward_item_qty"); rqty != nullptr && rqty->AsInt64(v) && v >= 0) {
                item.rewardItemQty = static_cast<uint16_t>(v);
            }
            result.mails.push_back(std::move(item));
        }
    }
    result.ok = true;
    return result;
}

SidecarResult SidecarClient::MarkMailRead(int64_t characterId, uint32_t mailId) {
    SidecarResult result{};
    if (transport_ == nullptr || characterId <= 0 || mailId == 0) {
        result.error = "invalid mark mail read request";
        return result;
    }
    std::ostringstream json;
    json << "{\"mail_id\":" << mailId << "}";
    SidecarHttpRequest req{
        "POST",
        "/internal/wydm/liveops/mail/" + std::to_string(characterId) + "/read",
        json.str(),
    };
    SidecarHttpResponse resp = transport_->Send(req);
    result.statusCode = resp.statusCode;
    result.ok = (resp.statusCode >= 200 && resp.statusCode < 300);
    if (!result.ok) {
        result.error = resp.error.empty() ? "mark mail read http error" : resp.error;
    }
    return result;
}

MailClaimResult SidecarClient::ClaimMail(int64_t characterId, uint32_t mailId, int freeCarrySlots) {
    MailClaimResult result{};
    result.mailId = mailId;
    if (transport_ == nullptr || characterId <= 0 || mailId == 0 || freeCarrySlots < 0) {
        result.error = "invalid claim mail request";
        return result;
    }
    std::ostringstream json;
    json << "{\"mail_id\":" << mailId << ",\"free_carry_slots\":" << freeCarrySlots << "}";
    SidecarHttpRequest req{
        "POST",
        "/internal/wydm/liveops/mail/" + std::to_string(characterId) + "/claim",
        json.str(),
    };
    SidecarHttpResponse resp = transport_->Send(req);
    result.statusCode = resp.statusCode;
    if (resp.statusCode == 409) {
        result.duplicateConflict = true;
        result.ok = false;
        result.error = "mail already claimed";
        return result;
    }
    if (resp.statusCode == 422) {
        result.inventoryFull = true;
        result.ok = false;
        result.error = "inventory full";
        return result;
    }
    if (resp.statusCode == 404) {
        result.notFound = true;
        result.ok = false;
        result.error = "mail not found";
        return result;
    }
    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        result.error = resp.error.empty() ? "claim mail http error" : resp.error;
        return result;
    }
    JsonValue root;
    JsonParser parser(resp.body);
    if (!parser.Parse(root) || root.type != JsonValue::Type::Object) {
        result.error = "invalid claim mail json";
        return result;
    }
    bool alreadyClaimed = false;
    if (const JsonValue* ac = root.Find("already_claimed")) {
        (void)ac->AsBool(alreadyClaimed);
    }
    if (alreadyClaimed) {
        result.duplicateConflict = true;
        result.ok = false;
        return result;
    }
    int64_t v = 0;
    if (const JsonValue* mid = root.Find("mail_id"); mid != nullptr && mid->AsInt64(v) && v > 0) {
        result.mailId = static_cast<uint32_t>(v);
    }
    if (const JsonValue* re = root.Find("reward_exp"); re != nullptr && re->AsInt64(v) && v >= 0) {
        result.rewardExp = static_cast<uint32_t>(v);
    }
    if (const JsonValue* rg = root.Find("reward_gold"); rg != nullptr && rg->AsInt64(v) && v >= 0) {
        result.rewardGold = static_cast<uint32_t>(v);
    }
    if (const JsonValue* rid = root.Find("reward_item_id"); rid != nullptr && rid->AsInt64(v) && v >= 0) {
        result.rewardItemId = static_cast<uint16_t>(v);
    }
    if (const JsonValue* rqty = root.Find("reward_item_qty"); rqty != nullptr && rqty->AsInt64(v) && v >= 0) {
        result.rewardItemQty = static_cast<uint16_t>(v);
    }
    result.ok = true;
    return result;
}

SidecarResult SidecarClient::DeleteMail(int64_t characterId, uint32_t mailId) {
    SidecarResult result{};
    if (transport_ == nullptr || characterId <= 0 || mailId == 0) {
        result.error = "invalid delete mail request";
        return result;
    }
    std::ostringstream json;
    json << "{\"mail_id\":" << mailId << "}";
    SidecarHttpRequest req{
        "POST",
        "/internal/wydm/liveops/mail/" + std::to_string(characterId) + "/delete",
        json.str(),
    };
    SidecarHttpResponse resp = transport_->Send(req);
    result.statusCode = resp.statusCode;
    result.ok = (resp.statusCode >= 200 && resp.statusCode < 300);
    if (!result.ok) {
        result.error = resp.error.empty() ? "delete mail http error" : resp.error;
    }
    return result;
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
