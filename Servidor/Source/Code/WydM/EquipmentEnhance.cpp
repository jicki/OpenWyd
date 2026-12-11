#include "WydM/EquipmentEnhance.h"

#include <algorithm>
#include <cmath>

namespace wydm {

double SuccessRateForLevel(int currentLevel) noexcept {
    if (currentLevel < 0 || currentLevel >= kMaxEnhanceLevel) {
        return 0.0;
    }
    if (currentLevel <= kSafeEnhanceLevel) {
        return 1.0;
    }
    // WYD M modern curve from +6..+14: gradual decay with pity backstop.
    static constexpr double kRates[kMaxEnhanceLevel] = {
        1.00, 1.00, 1.00, 1.00, 1.00, 1.00, // +0..+5 safe
        0.75, 0.65, 0.55, 0.45, 0.35,       // +6..+10
        0.25, 0.18, 0.12, 0.08              // +11..+14
    };
    return kRates[currentLevel];
}

int PityMaxForLevel(int currentLevel) noexcept {
    if (currentLevel <= kSafeEnhanceLevel) {
        return 1;
    }
    if (currentLevel <= 9) {
        return 4;
    }
    if (currentLevel <= 11) {
        return 6;
    }
    return 10;
}

EnhanceOutcome EvaluateEnhance(const EnhanceRequest& req, double roll01) noexcept {
    EnhanceOutcome out{};
    if (req.currentLevel < 0) {
        out.error = EnhanceError::InvalidLevel;
        return out;
    }
    if (req.currentLevel >= kMaxEnhanceLevel) {
        out.error = EnhanceError::AlreadyMaxLevel;
        out.newLevel = req.currentLevel;
        out.newPityCount = std::max(0, req.pityCount);
        return out;
    }
    if (std::isnan(roll01) || roll01 < 0.0 || roll01 >= 1.0) {
        out.error = EnhanceError::InvalidRoll;
        return out;
    }

    const int pityCount = std::max(0, req.pityCount);
    const int pityMax = PityMaxForLevel(req.currentLevel);
    const double rate = SuccessRateForLevel(req.currentLevel);

    out.ok = true;
    out.appliedSuccessRate = rate;

    if (pityCount >= pityMax) {
        out.succeeded = true;
        out.pityTriggered = true;
        out.newLevel = req.currentLevel + 1;
        out.newPityCount = 0;
        return out;
    }

    if (roll01 < rate) {
        out.succeeded = true;
        out.newLevel = req.currentLevel + 1;
        out.newPityCount = 0;
        return out;
    }

    // Failed attempt.
    out.succeeded = false;
    out.newPityCount = pityCount + 1;
    if (req.useProtection || req.currentLevel <= kSafeEnhanceLevel) {
        out.newLevel = req.currentLevel;
        out.destroyed = false;
    } else if (req.currentLevel >= 12) {
        out.newLevel = std::max(kSafeEnhanceLevel, req.currentLevel - 1);
        out.destroyed = true;
    } else {
        out.newLevel = std::max(kSafeEnhanceLevel, req.currentLevel - 1);
        out.destroyed = false;
    }
    return out;
}

} // namespace wydm
