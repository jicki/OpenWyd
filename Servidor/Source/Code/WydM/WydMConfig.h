#pragma once

#include <cstdint>

namespace wydm {

constexpr uint16_t kProtocolExtensionFlag = 0x4000;
constexpr int kMaxSupportedClasses = 5;

constexpr uint16_t kOpSkillPresetSync    = 0x4101;
constexpr uint16_t kOpTranscendenceCast  = 0x4102;
constexpr uint16_t kOpEquipEnhanceV2     = 0x4103;
constexpr uint16_t kOpEquipTransfer      = 0x4104;
constexpr uint16_t kOpSeasonProgress     = 0x4105;
constexpr uint16_t kOpSeasonClaim        = 0x4106;
constexpr uint16_t kOpRoyalArenaQueue    = 0x4107;
constexpr uint16_t kOpAutoHuntConfig     = 0x4108;
constexpr uint16_t kOpQuestProgress      = 0x4109;
constexpr uint16_t kOpMailAction         = 0x410A;

const char* RulesetVersion() noexcept;

} // namespace wydm
