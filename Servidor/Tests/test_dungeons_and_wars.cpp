#include "test_runner.h"

#include "Basedef.h"
#include "WydM/DungeonAndWarRules.h"
#include "WydM/SidecarClient.h"
#include "WydM/WydMConfig.h"

#include <array>
#include <string>
#include <vector>

namespace {

class StubWorldTransport final : public wydm::ISidecarTransport {
public:
    int nextStatus = 200;
    std::string nextBody;
    std::vector<wydm::SidecarHttpRequest> requests;

    wydm::SidecarHttpResponse Send(const wydm::SidecarHttpRequest& req) override {
        requests.push_back(req);
        return wydm::SidecarHttpResponse{nextStatus, nextBody, ""};
    }
};

} // namespace

TEST_CASE(nightmare_session_entry_waves_and_timeout_eviction) {
    wydm::NightmareSession session(wydm::NightmareTier::Arcan, /*maxParties=*/2, /*durationSec=*/900);
    session.Start(1000);
    EXPECT_TRUE(session.IsActive());
    EXPECT_EQ(session.CurrentWave(), 1);

    // Reject without ticket.
    EXPECT_FALSE(session.TryEnter(101, /*hasTicket=*/false));
    EXPECT_TRUE(session.TryEnter(101, /*hasTicket=*/true));
    EXPECT_FALSE(session.TryEnter(101, /*hasTicket=*/true)); // duplicate
    EXPECT_TRUE(session.TryEnter(102, /*hasTicket=*/true));
    EXPECT_FALSE(session.TryEnter(103, /*hasTicket=*/true)); // full

    EXPECT_TRUE(session.AdvanceWave());
    EXPECT_EQ(session.CurrentWave(), 2);
    EXPECT_TRUE(session.AdvanceWave());
    EXPECT_EQ(session.CurrentWave(), 3);
    EXPECT_FALSE(session.AdvanceWave()); // max 3 waves

    // Not expired yet at 1899.
    auto none = session.Tick(1899);
    EXPECT_TRUE(none.empty());
    EXPECT_TRUE(session.IsActive());

    // Expired at 1900 -> evicts both participants and deactivates.
    auto evicted = session.Tick(1900);
    EXPECT_FALSE(session.IsActive());
    EXPECT_EQ(evicted.size(), static_cast<size_t>(2));
    EXPECT_EQ(session.ParticipantCount(), static_cast<size_t>(0));
}

TEST_CASE(kefra_state_machine_kill_buff_restart_recovery_and_reset) {
    wydm::KefraStateMachine kefra;
    EXPECT_FALSE(kefra.IsDead());
    EXPECT_FALSE(kefra.IsGlobalBuffActive(1000));

    EXPECT_TRUE(kefra.OnBossKilled(/*killerGuild=*/77, /*nowSec=*/1000, /*buffDurationSec=*/3600, /*resetPeriodSec=*/86400));
    EXPECT_TRUE(kefra.IsDead());
    EXPECT_EQ(kefra.KillerGuild(), static_cast<uint16_t>(77));
    EXPECT_TRUE(kefra.IsGlobalBuffActive(2000));

    // Double kill while dead is rejected.
    EXPECT_FALSE(kefra.OnBossKilled(88, 2000, 3600, 86400));

    // Persist & restore across server restart.
    wydm::KefraSnapshot snap = kefra.ExportSnapshot();
    wydm::KefraStateMachine restored;
    restored.RestoreSnapshot(snap);
    EXPECT_TRUE(restored.IsDead());
    EXPECT_EQ(restored.KillerGuild(), static_cast<uint16_t>(77));
    EXPECT_TRUE(restored.IsGlobalBuffActive(4599));
    EXPECT_FALSE(restored.IsGlobalBuffActive(4600));

    // Periodic reset respawns Kefra at 1000 + 86400 = 87400.
    restored.Tick(87399);
    EXPECT_TRUE(restored.IsDead());
    restored.Tick(87400);
    EXPECT_FALSE(restored.IsDead());
    EXPECT_EQ(restored.KillerGuild(), static_cast<uint16_t>(0));
}

TEST_CASE(royal_arena_matchmaking_scoring_and_settlement) {
    wydm::RoyalArenaMatch match;
    EXPECT_TRUE(match.Enqueue(1, 1500));
    EXPECT_TRUE(match.Enqueue(2, 1400));
    EXPECT_TRUE(match.Enqueue(3, 1300));
    EXPECT_TRUE(match.Enqueue(4, 1200));
    EXPECT_FALSE(match.Enqueue(1, 1500)); // duplicate

    EXPECT_TRUE(match.StartMatch());
    EXPECT_EQ(match.TeamSize(0), static_cast<size_t>(2));
    EXPECT_EQ(match.TeamSize(1), static_cast<size_t>(2));

    // Snake draft balances ratings: Team 0 = {1 (1500), 4 (1200)}, Team 1 = {2 (1400), 3 (1300)}.
    EXPECT_EQ(match.TeamOf(1), 0);
    EXPECT_EQ(match.TeamOf(4), 0);
    EXPECT_EQ(match.TeamOf(2), 1);
    EXPECT_EQ(match.TeamOf(3), 1);

    // Friendly fire kill does not award points.
    EXPECT_FALSE(match.RecordKill(1, 4));
    // Valid cross-team kills award kill points.
    EXPECT_TRUE(match.RecordKill(1, 2));
    EXPECT_TRUE(match.RecordKill(1, 3));

    auto summary = match.Finalize();
    EXPECT_TRUE(summary.completed);
    EXPECT_EQ(summary.winnerTeam, 0);
    EXPECT_EQ(summary.mvpPlayerId, 1);
    EXPECT_GT(summary.teamScores[0], summary.teamScores[1]);
}

TEST_CASE(kingdom_war_scoring_and_siege_lord_handover_clears_diplomacy_conflicts) {
    wydm::KingdomAndSiegeController ctrl;

    // Dual Kingdom War scoring.
    ctrl.StartKingdomWar();
    ctrl.AddKingdomScore(wydm::KingdomSide::Blue, 120);
    ctrl.AddKingdomScore(wydm::KingdomSide::Red, 185);
    auto rvr = ctrl.FinishKingdomWar();
    EXPECT_EQ(static_cast<int>(rvr.winner), static_cast<int>(wydm::KingdomSide::Red));
    EXPECT_EQ(rvr.blueScore, 120);
    EXPECT_EQ(rvr.redScore, 185);

    // Diplomacy mutual-exclusion & Siege handover invariants.
    std::array<uint16_t, 5> chargedGuilds = {10, 20, 30, 40, 10};
    ctrl.SetGuildAlly(10, 50);
    EXPECT_EQ(ctrl.GetGuildAlly(10), static_cast<uint16_t>(50));
    EXPECT_EQ(ctrl.GetGuildAlly(50), static_cast<uint16_t>(10));

    // Declaring war between allied guilds breaks the alliance so friendly fire state cannot conflict.
    ctrl.DeclareGuildWar(10, 50);
    EXPECT_EQ(ctrl.GetGuildAlly(10), static_cast<uint16_t>(0));
    EXPECT_EQ(ctrl.GetGuildAlly(50), static_cast<uint16_t>(0));
    EXPECT_EQ(ctrl.GetGuildWar(10), static_cast<uint16_t>(50));
    EXPECT_EQ(ctrl.GetGuildWar(50), static_cast<uint16_t>(10));

    // Siege handover of Noatum Castle (zone 4) from Guild 10 to Guild 50:
    // - updates chargedGuilds[4] atomically to 50 (no dual lord)
    // - clears active war between outgoing lord (10) and incoming lord (50)
    // - validates single-owner invariant for zone 4
    EXPECT_TRUE(ctrl.TransferZoneOwnership(4, 50, chargedGuilds));
    EXPECT_EQ(chargedGuilds[4], static_cast<uint16_t>(50));
    EXPECT_EQ(ctrl.GetZoneOwner(4), static_cast<uint16_t>(50));
    EXPECT_EQ(ctrl.GetGuildWar(10), static_cast<uint16_t>(0));
    EXPECT_EQ(ctrl.GetGuildWar(50), static_cast<uint16_t>(0));
    EXPECT_FALSE(ctrl.HasDiplomacyConflict(10));
    EXPECT_FALSE(ctrl.HasDiplomacyConflict(50));

    // Invalid zone index rejected.
    EXPECT_FALSE(ctrl.TransferZoneOwnership(5, 60, chargedGuilds));
}

TEST_CASE(royal_arena_disconnect_in_queue_and_active_match_prevents_deadlock) {
    // 1. Disconnect while in queue removes player cleanly.
    wydm::RoyalArenaMatch queued;
    EXPECT_TRUE(queued.Enqueue(10, 1400));
    EXPECT_TRUE(queued.Enqueue(20, 1300));
    EXPECT_EQ(queued.QueueSize(), static_cast<size_t>(2));
    EXPECT_TRUE(queued.RemoveDisconnected(10));
    EXPECT_FALSE(queued.RemoveDisconnected(10)); // already removed
    EXPECT_EQ(queued.QueueSize(), static_cast<size_t>(1));
    EXPECT_FALSE(queued.StartMatch()); // only 1 player left

    // 2. Disconnect during active 1v1 match triggers immediate settlement (no deadlock).
    wydm::RoyalArenaMatch duel;
    EXPECT_TRUE(duel.Enqueue(101, 1500));
    EXPECT_TRUE(duel.Enqueue(202, 1450));
    EXPECT_TRUE(duel.StartMatch());
    EXPECT_TRUE(duel.IsActive());
    EXPECT_FALSE(duel.IsFinished());

    wydm::RoyalArenaSummary settlement{};
    EXPECT_TRUE(duel.RemoveDisconnected(202, &settlement));
    EXPECT_TRUE(duel.IsFinished());
    EXPECT_FALSE(duel.IsActive());
    EXPECT_TRUE(settlement.completed);
    EXPECT_EQ(settlement.winnerTeam, duel.TeamOf(101));
    EXPECT_EQ(settlement.mvpPlayerId, 101);
    EXPECT_EQ(duel.ActiveCount(), static_cast<size_t>(1));

    // 3. Disconnect during 2v2 match: 1st disconnect keeps match alive, 2nd on same team settles by forfeit.
    wydm::RoyalArenaMatch match2v2;
    EXPECT_TRUE(match2v2.Enqueue(1, 1600)); // Team 0
    EXPECT_TRUE(match2v2.Enqueue(2, 1500)); // Team 1
    EXPECT_TRUE(match2v2.Enqueue(3, 1400)); // Team 1
    EXPECT_TRUE(match2v2.Enqueue(4, 1300)); // Team 0
    EXPECT_TRUE(match2v2.StartMatch());

    EXPECT_TRUE(match2v2.RecordKill(2, 1)); // Team 1 leads on points before forfeiting
    wydm::RoyalArenaSummary mid{};
    EXPECT_TRUE(match2v2.RemoveDisconnected(2, &mid));
    EXPECT_FALSE(match2v2.IsFinished());
    EXPECT_FALSE(mid.completed);
    EXPECT_EQ(match2v2.TeamSize(1), static_cast<size_t>(1));

    // Disconnected player cannot score kills anymore.
    EXPECT_FALSE(match2v2.RecordKill(2, 4));

    wydm::RoyalArenaSummary forfeit{};
    EXPECT_TRUE(match2v2.RemoveDisconnected(3, &forfeit));
    EXPECT_TRUE(match2v2.IsFinished());
    EXPECT_TRUE(forfeit.completed);
    EXPECT_EQ(forfeit.winnerTeam, 0); // Team 0 wins by forfeit even though Team 1 led on kills
    EXPECT_EQ(match2v2.TeamSize(1), static_cast<size_t>(0));
}

TEST_CASE(kefra_and_royal_arena_sidecar_client_roundtrip) {
    StubWorldTransport transport;
    wydm::SidecarClient client(&transport);

    // 1. Persist Kefra kill state via PUT /v1/world/kefra.
    transport.nextStatus = 200;
    transport.nextBody = R"({"status":"ok"})";
    wydm::KefraStatePayload putPayload{};
    putPayload.isDead = true;
    putPayload.killedAtEpoch = 1000;
    putPayload.resetAtEpoch = 87400;
    putPayload.buffExpiresEpoch = 4600;
    putPayload.killerGuildId = 77;
    putPayload.buffActive = true;

    auto putRes = client.PutKefraState(putPayload);
    EXPECT_TRUE(putRes.ok);
    EXPECT_EQ(transport.requests.size(), static_cast<size_t>(1));
    EXPECT_EQ(transport.requests[0].method, std::string("PUT"));
    EXPECT_EQ(transport.requests[0].path, std::string("/v1/world/kefra"));

    // 2. Restore Kefra state via GET /v1/world/kefra and hydrate KefraStateMachine.
    transport.nextStatus = 200;
    transport.nextBody = R"({"is_dead":true,"killed_at_epoch":1000,"reset_at_epoch":87400,"buff_expires_epoch":4600,"killer_guild_id":77,"buff_active":true})";
    auto getRes = client.GetKefraState();
    EXPECT_TRUE(getRes.ok);
    EXPECT_TRUE(getRes.state.isDead);
    EXPECT_EQ(getRes.state.killerGuildId, 77);
    EXPECT_EQ(getRes.state.killedAtEpoch, static_cast<int64_t>(1000));
    EXPECT_EQ(getRes.state.resetAtEpoch, static_cast<int64_t>(87400));
    EXPECT_EQ(getRes.state.buffExpiresEpoch, static_cast<int64_t>(4600));
    EXPECT_TRUE(getRes.state.buffActive);

    wydm::KefraStateMachine restored;
    wydm::KefraSnapshot snap{};
    snap.dead = getRes.state.isDead;
    snap.killerGuild = static_cast<uint16_t>(getRes.state.killerGuildId);
    snap.killedAtSec = static_cast<uint64_t>(getRes.state.killedAtEpoch);
    snap.nextResetSec = static_cast<uint64_t>(getRes.state.resetAtEpoch);
    snap.buffExpiresSec = static_cast<uint64_t>(getRes.state.buffExpiresEpoch);
    restored.RestoreSnapshot(snap);
    EXPECT_TRUE(restored.IsDead());
    EXPECT_EQ(restored.KillerGuild(), static_cast<uint16_t>(77));
    EXPECT_TRUE(restored.IsGlobalBuffActive(4599));
    EXPECT_FALSE(restored.IsGlobalBuffActive(4600));

    // 3. Record Royal Arena result (201 Created, then 409 duplicate).
    wydm::RoyalArenaResultPayload arenaPayload{};
    arenaPayload.matchId = "royal-arena-1-1000";
    arenaPayload.winnerCharacterId = 5001;
    arenaPayload.participantCount = 4;
    arenaPayload.durationSec = 185;
    arenaPayload.winnerTeam = 0;
    arenaPayload.teamAScore = 70;
    arenaPayload.teamBScore = 20;
    arenaPayload.mvpPlayerId = 101;

    transport.nextStatus = 201;
    transport.nextBody = R"({"status":"created","id":1,"match_id":"royal-arena-1-1000"})";
    auto arenaRes = client.RecordRoyalArenaResult(arenaPayload);
    EXPECT_TRUE(arenaRes.ok);
    EXPECT_FALSE(arenaRes.duplicateConflict);
    EXPECT_EQ(transport.requests.back().method, std::string("POST"));
    EXPECT_EQ(transport.requests.back().path, std::string("/v1/world/royal-arena/results"));

    transport.nextStatus = 409;
    transport.nextBody = R"({"error":"duplicate"})";
    auto dupRes = client.RecordRoyalArenaResult(arenaPayload);
    EXPECT_FALSE(dupRes.ok);
    EXPECT_TRUE(dupRes.duplicateConflict);
}

TEST_CASE(royal_arena_wire_packet_0x4107_layout) {
    EXPECT_EQ(wydm::kOpRoyalArenaQueue, static_cast<uint16_t>(0x4107u));
    EXPECT_EQ(static_cast<uint16_t>(_MSG_RoyalArenaQueue), static_cast<uint16_t>(0x4107u));
    EXPECT_EQ(sizeof(MSG_RoyalArenaQueue), static_cast<size_t>(32));
}

TEST_CASE(nightmare_full_wave_cycle_and_reentry_after_clear) {
    wydm::NightmareSession session(wydm::NightmareTier::Normal, /*maxParties=*/3, /*durationSec=*/900);
    session.Start(5000);
    EXPECT_TRUE(session.TryEnter(11, true));
    EXPECT_TRUE(session.TryEnter(12, true));
    EXPECT_TRUE(session.TryEnter(13, true));
    EXPECT_FALSE(session.TryEnter(14, true)); // capacity reached

    EXPECT_TRUE(session.AdvanceWave()); // 2
    EXPECT_TRUE(session.AdvanceWave()); // 3
    EXPECT_FALSE(session.AdvanceWave());

    auto evicted = session.Tick(5900);
    EXPECT_EQ(evicted.size(), static_cast<size_t>(3));
    EXPECT_FALSE(session.IsActive());
    EXPECT_FALSE(session.TryEnter(14, true)); // inactive rejects entry

    // Fresh cycle allows previous and new players to enter again.
    session.Start(6000);
    EXPECT_TRUE(session.TryEnter(11, true));
    EXPECT_TRUE(session.TryEnter(14, true));
    EXPECT_EQ(session.ParticipantCount(), static_cast<size_t>(2));
}

TEST_CASE(nightmare_prep_window_entry_aligned_on_wave_start_does_not_expire_early) {
    wydm::NightmareSession session(wydm::NightmareTier::Normal, /*maxParties=*/3, /*durationSec=*/900);

    // Party leader enters during the 4-minute prep window (t = 1000).
    session.Start(1000);
    EXPECT_TRUE(session.TryEnter(11, true));
    EXPECT_TRUE(session.TryEnter(12, true));

    // Actual 900s mob wave starts 240s later (t = 1240): align end time without clearing participants.
    session.ExtendDurationFrom(1240);
    EXPECT_TRUE(session.AdvanceWave());
    EXPECT_EQ(session.ParticipantCount(), static_cast<size_t>(2));
    EXPECT_EQ(session.CurrentWave(), 2);

    // Original prep-based deadline (1900) and 2139 must NOT evict participants early.
    EXPECT_TRUE(session.Tick(1900).empty());
    EXPECT_TRUE(session.IsActive());
    EXPECT_TRUE(session.Tick(2139).empty());
    EXPECT_TRUE(session.IsActive());

    // Exact aligned deadline (1240 + 900 = 2140) evicts both leaders cleanly.
    auto evicted = session.Tick(2140);
    EXPECT_FALSE(session.IsActive());
    EXPECT_EQ(evicted.size(), static_cast<size_t>(2));
}

TEST_CASE(kefra_remaining_buff_seconds_and_gm_reset_reenables_kill) {
    wydm::KefraStateMachine kefra;
    EXPECT_EQ(kefra.RemainingBuffSeconds(1000), static_cast<uint64_t>(0));

    EXPECT_TRUE(kefra.OnBossKilled(/*killerGuild=*/55, /*nowSec=*/1000, /*buffDurationSec=*/3600, /*resetPeriodSec=*/86400));
    EXPECT_EQ(kefra.RemainingBuffSeconds(1000), static_cast<uint64_t>(3600));
    EXPECT_EQ(kefra.RemainingBuffSeconds(2200), static_cast<uint64_t>(2400));
    EXPECT_EQ(kefra.RemainingBuffSeconds(4599), static_cast<uint64_t>(1));
    EXPECT_EQ(kefra.RemainingBuffSeconds(4600), static_cast<uint64_t>(0));

    // While dead, second kill is rejected until GM /createkefra resets snapshot.
    EXPECT_FALSE(kefra.OnBossKilled(66, 2000, 3600, 86400));
    kefra.RestoreSnapshot(wydm::KefraSnapshot{});
    EXPECT_FALSE(kefra.IsDead());
    EXPECT_EQ(kefra.RemainingBuffSeconds(2000), static_cast<uint64_t>(0));

    // Re-enabled kill succeeds with new guild and buff duration.
    EXPECT_TRUE(kefra.OnBossKilled(/*killerGuild=*/66, /*nowSec=*/2000, /*buffDurationSec=*/3600, /*resetPeriodSec=*/86400));
    EXPECT_TRUE(kefra.IsDead());
    EXPECT_EQ(kefra.KillerGuild(), static_cast<uint16_t>(66));
    EXPECT_EQ(kefra.RemainingBuffSeconds(2500), static_cast<uint64_t>(3100));
}
