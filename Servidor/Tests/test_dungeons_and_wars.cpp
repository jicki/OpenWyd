#include "test_runner.h"

#include "WydM/DungeonAndWarRules.h"

#include <array>
#include <vector>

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
