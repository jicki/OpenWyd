#pragma once

#include <cstdint>

namespace wydm {

constexpr int kSafeEnhanceLevel = 5;
constexpr int kMaxEnhanceLevel = 15;

enum class EnhanceError : uint8_t {
    None = 0,
    InvalidLevel = 1,
    AlreadyMaxLevel = 2,
    InvalidRoll = 3,
};

struct EnhanceRequest {
    int currentLevel = 0;
    int pityCount = 0;
    bool useProtection = false;
};

struct EnhanceOutcome {
    bool ok = false;
    EnhanceError error = EnhanceError::None;
    bool succeeded = false;
    bool pityTriggered = false;
    bool destroyed = false;
    int newLevel = 0;
    int newPityCount = 0;
    double appliedSuccessRate = 0.0;
};

double SuccessRateForLevel(int currentLevel) noexcept;
int PityMaxForLevel(int currentLevel) noexcept;
EnhanceOutcome EvaluateEnhance(const EnhanceRequest& req, double roll01) noexcept;

} // namespace wydm
