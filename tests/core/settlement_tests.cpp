#include <cstdint>
#include <initializer_list>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "poker_core/hand_rank.h"
#include "poker_core/pot_manager.h"
#include "poker_core/settlement.h"

namespace {

using poker::core::BuildPotLayout;
using poker::core::Contribution;
using poker::core::HandCategory;
using poker::core::HandRank;
using poker::core::PlayerHandResult;
using poker::core::PlayerPayout;
using poker::core::Pot;
using poker::core::PotLayout;
using poker::core::PotRefund;
using poker::core::SettlePots;
using poker::core::SettlementResult;

constexpr std::uint64_t kA = 11;
constexpr std::uint64_t kB = 12;
constexpr std::uint64_t kC = 13;

Contribution Contributed(std::uint64_t player_id,
                         int seat,
                         std::int64_t amount,
                         bool folded = false) {
    return Contribution{player_id, seat, amount, folded};
}

HandRank Rank(HandCategory category, std::initializer_list<int> tiebreak) {
    HandRank rank;
    rank.category = category;
    for (const int value : tiebreak) {
        if (rank.tiebreak_count >= rank.tiebreak.size()) {
            break;
        }
        rank.tiebreak[rank.tiebreak_count++] =
            static_cast<std::uint8_t>(value);
    }
    return rank;
}

PlayerHandResult Rated(std::uint64_t player_id,
                       int seat,
                       HandRank rank) {
    PlayerHandResult hand;
    hand.player_id = player_id;
    hand.seat = seat;
    hand.rank = rank;
    hand.has_rank = true;
    return hand;
}

PlayerHandResult Unrated(std::uint64_t player_id, int seat) {
    PlayerHandResult hand;
    hand.player_id = player_id;
    hand.seat = seat;
    return hand;
}

PotLayout SinglePotLayout(std::int64_t amount,
                          std::vector<std::uint64_t> contributor_ids,
                          std::vector<std::uint64_t> eligible_ids) {
    PotLayout layout;
    Pot pot;
    pot.amount = amount;
    pot.cap = amount;
    pot.contributor_ids = std::move(contributor_ids);
    pot.eligible_ids = std::move(eligible_ids);
    layout.pots.push_back(std::move(pot));
    layout.total_pot = amount;
    layout.total_committed = amount;
    return layout;
}

void AddRefund(PotLayout& layout,
               std::uint64_t player_id,
               int seat,
               std::int64_t amount) {
    layout.refunds.push_back(PotRefund{player_id, seat, amount});
    layout.total_refunded += amount;
    layout.total_committed += amount;
}

void ExpectBalanced(const SettlementResult& settlement) {
    EXPECT_EQ(settlement.total_pot, settlement.total_awarded);

    std::int64_t paid_out = 0;
    for (const PlayerPayout& payout : settlement.payouts) {
        paid_out += payout.total;
    }
    EXPECT_EQ(paid_out, settlement.total_awarded + settlement.total_refunded);
}

// --- BuildPotLayout ---------------------------------------------------------

TEST(PotManagerTest, EmptyContributionsProduceEmptyLayout) {
    const PotLayout layout = BuildPotLayout({});

    EXPECT_TRUE(layout.pots.empty());
    EXPECT_TRUE(layout.refunds.empty());
    EXPECT_EQ(layout.total_committed, 0);
    EXPECT_EQ(layout.total_pot, 0);
    EXPECT_EQ(layout.total_refunded, 0);
}

TEST(PotManagerTest, IgnoresNonPositiveContributions) {
    const PotLayout layout = BuildPotLayout({
        Contributed(kA, 0, 0),
        Contributed(kB, 1, -25),
    });

    EXPECT_TRUE(layout.pots.empty());
    EXPECT_TRUE(layout.refunds.empty());
    EXPECT_EQ(layout.total_committed, 0);
}

TEST(PotManagerTest, RefundsSingleContributor) {
    const PotLayout layout = BuildPotLayout({Contributed(kA, 0, 40)});

    EXPECT_TRUE(layout.pots.empty());
    ASSERT_EQ(layout.refunds.size(), 1u);
    EXPECT_EQ(layout.refunds[0].player_id, kA);
    EXPECT_EQ(layout.refunds[0].seat, 0);
    EXPECT_EQ(layout.refunds[0].amount, 40);
    EXPECT_EQ(layout.total_pot, 0);
    EXPECT_EQ(layout.total_refunded, 40);
    EXPECT_EQ(layout.total_committed, 40);
}

TEST(PotManagerTest, BuildsSingleMainPot) {
    const PotLayout layout = BuildPotLayout({
        Contributed(kA, 0, 100),
        Contributed(kB, 1, 100),
        Contributed(kC, 2, 100),
    });

    ASSERT_EQ(layout.pots.size(), 1u);
    EXPECT_EQ(layout.pots[0].amount, 300);
    EXPECT_EQ(layout.pots[0].cap, 100);
    EXPECT_EQ(layout.pots[0].contributor_ids,
              (std::vector<std::uint64_t>{kA, kB, kC}));
    EXPECT_EQ(layout.pots[0].eligible_ids,
              (std::vector<std::uint64_t>{kA, kB, kC}));
    EXPECT_TRUE(layout.refunds.empty());
    EXPECT_EQ(layout.total_pot, 300);
    EXPECT_EQ(layout.total_refunded, 0);
    EXPECT_EQ(layout.total_committed, 300);
}

TEST(PotManagerTest, BuildsSidePotsAboveShortAllIns) {
    const PotLayout layout = BuildPotLayout({
        Contributed(kA, 0, 100),
        Contributed(kB, 1, 50),
        Contributed(kC, 2, 20),
    });

    ASSERT_EQ(layout.pots.size(), 2u);
    EXPECT_EQ(layout.pots[0].amount, 60);
    EXPECT_EQ(layout.pots[0].cap, 20);
    EXPECT_EQ(layout.pots[0].contributor_ids,
              (std::vector<std::uint64_t>{kA, kB, kC}));
    EXPECT_EQ(layout.pots[0].eligible_ids,
              (std::vector<std::uint64_t>{kA, kB, kC}));
    EXPECT_EQ(layout.pots[1].amount, 60);
    EXPECT_EQ(layout.pots[1].cap, 50);
    EXPECT_EQ(layout.pots[1].contributor_ids,
              (std::vector<std::uint64_t>{kA, kB}));
    EXPECT_EQ(layout.pots[1].eligible_ids,
              (std::vector<std::uint64_t>{kA, kB}));

    ASSERT_EQ(layout.refunds.size(), 1u);
    EXPECT_EQ(layout.refunds[0].player_id, kA);
    EXPECT_EQ(layout.refunds[0].seat, 0);
    EXPECT_EQ(layout.refunds[0].amount, 50);
    EXPECT_EQ(layout.total_pot, 120);
    EXPECT_EQ(layout.total_refunded, 50);
    EXPECT_EQ(layout.total_committed, 170);
}

TEST(PotManagerTest, FoldedChipsStayInPotButAreNotEligible) {
    const PotLayout layout = BuildPotLayout({
        Contributed(kA, 0, 100, true),
        Contributed(kB, 1, 100),
        Contributed(kC, 2, 100),
    });

    ASSERT_EQ(layout.pots.size(), 1u);
    EXPECT_EQ(layout.pots[0].amount, 300);
    EXPECT_EQ(layout.pots[0].contributor_ids,
              (std::vector<std::uint64_t>{kA, kB, kC}));
    EXPECT_EQ(layout.pots[0].eligible_ids,
              (std::vector<std::uint64_t>{kB, kC}));
    EXPECT_TRUE(layout.refunds.empty());
    EXPECT_EQ(layout.total_pot, 300);
}

TEST(PotManagerTest, FoldedContributionStillFundsEveryLayer) {
    // Level 20: 60 chips with three contributors. Level 60: 80 chips from A
    // and B, but only B can win it. A's 40-chip excess is uncalled.
    const PotLayout layout = BuildPotLayout({
        Contributed(kA, 0, 100, true),
        Contributed(kB, 1, 60),
        Contributed(kC, 2, 20),
    });

    ASSERT_EQ(layout.pots.size(), 2u);
    EXPECT_EQ(layout.pots[0].amount, 60);
    EXPECT_EQ(layout.pots[0].contributor_ids,
              (std::vector<std::uint64_t>{kA, kB, kC}));
    EXPECT_EQ(layout.pots[0].eligible_ids,
              (std::vector<std::uint64_t>{kB, kC}));
    EXPECT_EQ(layout.pots[1].amount, 80);
    EXPECT_EQ(layout.pots[1].contributor_ids,
              (std::vector<std::uint64_t>{kA, kB}));
    EXPECT_EQ(layout.pots[1].eligible_ids,
              (std::vector<std::uint64_t>{kB}));

    ASSERT_EQ(layout.refunds.size(), 1u);
    EXPECT_EQ(layout.refunds[0].player_id, kA);
    EXPECT_EQ(layout.refunds[0].amount, 40);
    EXPECT_EQ(layout.total_pot, 140);
    EXPECT_EQ(layout.total_refunded, 40);
    EXPECT_EQ(layout.total_committed, 180);
}

TEST(PotManagerTest, RefundsUncalledTopLayer) {
    const PotLayout layout = BuildPotLayout({
        Contributed(kA, 0, 100),
        Contributed(kB, 1, 50),
    });

    ASSERT_EQ(layout.pots.size(), 1u);
    EXPECT_EQ(layout.pots[0].amount, 100);
    EXPECT_EQ(layout.pots[0].cap, 50);
    EXPECT_EQ(layout.pots[0].contributor_ids,
              (std::vector<std::uint64_t>{kA, kB}));

    ASSERT_EQ(layout.refunds.size(), 1u);
    EXPECT_EQ(layout.refunds[0].player_id, kA);
    EXPECT_EQ(layout.refunds[0].amount, 50);
    EXPECT_EQ(layout.total_pot, 100);
    EXPECT_EQ(layout.total_refunded, 50);
}

TEST(PotManagerTest, OrdersContributorsAndEligibleIdsBySeat) {
    const PotLayout layout = BuildPotLayout({
        Contributed(kC, 2, 30),
        Contributed(kA, 0, 30),
        Contributed(kB, 1, 30),
    });

    ASSERT_EQ(layout.pots.size(), 1u);
    EXPECT_EQ(layout.pots[0].contributor_ids,
              (std::vector<std::uint64_t>{kA, kB, kC}));
    EXPECT_EQ(layout.pots[0].eligible_ids,
              (std::vector<std::uint64_t>{kA, kB, kC}));
}

TEST(PotManagerTest, RefundsLayersWithoutLiveContenders) {
    // Degenerate but must stay conservative: no layer has an eligible player,
    // so every chip returns to its owner.
    const PotLayout layout = BuildPotLayout({
        Contributed(kA, 0, 100, true),
        Contributed(kB, 1, 50, true),
    });

    EXPECT_TRUE(layout.pots.empty());
    ASSERT_EQ(layout.refunds.size(), 2u);
    EXPECT_EQ(layout.refunds[0].player_id, kA);
    EXPECT_EQ(layout.refunds[0].amount, 100);
    EXPECT_EQ(layout.refunds[1].player_id, kB);
    EXPECT_EQ(layout.refunds[1].amount, 50);
    EXPECT_EQ(layout.total_refunded, 150);
    EXPECT_EQ(layout.total_committed, 150);
}

// --- SettlePots -------------------------------------------------------------

TEST(SettlementTest, SinglePotGoesToBestHand) {
    const PotLayout layout = BuildPotLayout({
        Contributed(kA, 0, 100),
        Contributed(kB, 1, 100),
        Contributed(kC, 2, 100),
    });
    const std::vector<PlayerHandResult> hands = {
        Rated(kA, 0, Rank(HandCategory::OnePair, {14, 13})),
        Rated(kB, 1, Rank(HandCategory::HighCard, {13, 12, 11, 9, 7})),
        Rated(kC, 2, Rank(HandCategory::OnePair, {13, 12})),
    };

    const auto result = SettlePots(layout, hands, 0, 6);
    ASSERT_TRUE(result.ok()) << result.error().code << ": "
                             << result.error().message;
    const SettlementResult& settlement = result.value();

    ASSERT_EQ(settlement.awards.size(), 1u);
    EXPECT_EQ(settlement.awards[0].amount, 300);
    EXPECT_EQ(settlement.awards[0].winner_ids,
              (std::vector<std::uint64_t>{kA}));
    EXPECT_EQ(settlement.awards[0].winner_amounts,
              (std::vector<std::int64_t>{300}));
    EXPECT_EQ(settlement.total_pot, 300);
    EXPECT_EQ(settlement.total_awarded, 300);
    EXPECT_EQ(settlement.total_refunded, 0);

    ASSERT_EQ(settlement.payouts.size(), 1u);
    EXPECT_EQ(settlement.payouts[0].player_id, kA);
    EXPECT_EQ(settlement.payouts[0].seat, 0);
    EXPECT_EQ(settlement.payouts[0].from_pots, 300);
    EXPECT_EQ(settlement.payouts[0].refunded, 0);
    EXPECT_EQ(settlement.payouts[0].total, 300);

    const PlayerPayout* payout = settlement.FindPayout(kA);
    ASSERT_NE(payout, nullptr);
    EXPECT_EQ(payout->total, 300);
    EXPECT_EQ(settlement.FindPayout(kB), nullptr);
    ExpectBalanced(settlement);
}

TEST(SettlementTest, SidePotsCanBeWonByDifferentPlayers) {
    const PotLayout layout = BuildPotLayout({
        Contributed(kA, 0, 100),
        Contributed(kB, 1, 50),
        Contributed(kC, 2, 20),
    });
    const std::vector<PlayerHandResult> hands = {
        Rated(kA, 0, Rank(HandCategory::OnePair, {14, 13})),
        Rated(kB, 1, Rank(HandCategory::HighCard, {13, 12, 11, 9, 7})),
        Rated(kC, 2, Rank(HandCategory::TwoPair, {8, 5, 14})),
    };

    const auto result = SettlePots(layout, hands, 0, 6);
    ASSERT_TRUE(result.ok()) << result.error().code << ": "
                             << result.error().message;
    const SettlementResult& settlement = result.value();

    ASSERT_EQ(settlement.awards.size(), 2u);
    EXPECT_EQ(settlement.awards[0].amount, 60);
    EXPECT_EQ(settlement.awards[0].winner_ids,
              (std::vector<std::uint64_t>{kC}));
    EXPECT_EQ(settlement.awards[1].amount, 60);
    EXPECT_EQ(settlement.awards[1].winner_ids,
              (std::vector<std::uint64_t>{kA}));
    EXPECT_EQ(settlement.total_awarded, 120);
    EXPECT_EQ(settlement.total_refunded, 50);

    ASSERT_EQ(settlement.payouts.size(), 2u);
    EXPECT_EQ(settlement.payouts[0].player_id, kA);
    EXPECT_EQ(settlement.payouts[0].from_pots, 60);
    EXPECT_EQ(settlement.payouts[0].refunded, 50);
    EXPECT_EQ(settlement.payouts[0].total, 110);
    EXPECT_EQ(settlement.payouts[1].player_id, kC);
    EXPECT_EQ(settlement.payouts[1].from_pots, 60);
    EXPECT_EQ(settlement.payouts[1].refunded, 0);
    EXPECT_EQ(settlement.payouts[1].total, 60);
    EXPECT_EQ(settlement.FindPayout(kB), nullptr);
    ExpectBalanced(settlement);
}

TEST(SettlementTest, FoldedPlayerCannotWinThePot) {
    const PotLayout layout = BuildPotLayout({
        Contributed(kA, 0, 100, true),
        Contributed(kB, 1, 100),
        Contributed(kC, 2, 100),
    });
    const std::vector<PlayerHandResult> hands = {
        Rated(kB, 1, Rank(HandCategory::OnePair, {14, 13})),
        Rated(kC, 2, Rank(HandCategory::HighCard, {14, 12, 9, 7, 5})),
    };

    const auto result = SettlePots(layout, hands, 0, 6);
    ASSERT_TRUE(result.ok()) << result.error().code << ": "
                             << result.error().message;
    const SettlementResult& settlement = result.value();

    ASSERT_EQ(settlement.awards.size(), 1u);
    EXPECT_EQ(settlement.awards[0].winner_ids,
              (std::vector<std::uint64_t>{kB}));
    EXPECT_EQ(settlement.awards[0].winner_amounts,
              (std::vector<std::int64_t>{300}));
    EXPECT_EQ(settlement.FindPayout(kA), nullptr);
    ASSERT_EQ(settlement.payouts.size(), 1u);
    EXPECT_EQ(settlement.payouts[0].player_id, kB);
    EXPECT_EQ(settlement.payouts[0].total, 300);
    ExpectBalanced(settlement);
}

TEST(SettlementTest, UncalledBetIsReturnedToTheBettor) {
    const PotLayout layout = BuildPotLayout({
        Contributed(kA, 0, 100),
        Contributed(kB, 1, 50),
    });
    const std::vector<PlayerHandResult> hands = {
        Rated(kA, 0, Rank(HandCategory::HighCard, {14, 12, 9, 7, 5})),
        Rated(kB, 1, Rank(HandCategory::OnePair, {14, 13})),
    };

    const auto result = SettlePots(layout, hands, 0, 6);
    ASSERT_TRUE(result.ok()) << result.error().code << ": "
                             << result.error().message;
    const SettlementResult& settlement = result.value();

    ASSERT_EQ(settlement.awards.size(), 1u);
    EXPECT_EQ(settlement.awards[0].amount, 100);
    EXPECT_EQ(settlement.awards[0].winner_ids,
              (std::vector<std::uint64_t>{kB}));
    EXPECT_EQ(settlement.total_awarded, 100);
    EXPECT_EQ(settlement.total_refunded, 50);

    const PlayerPayout* a = settlement.FindPayout(kA);
    ASSERT_NE(a, nullptr);
    EXPECT_EQ(a->from_pots, 0);
    EXPECT_EQ(a->refunded, 50);
    EXPECT_EQ(a->total, 50);

    const PlayerPayout* b = settlement.FindPayout(kB);
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(b->from_pots, 100);
    EXPECT_EQ(b->refunded, 0);
    EXPECT_EQ(b->total, 100);
    ExpectBalanced(settlement);
}

TEST(SettlementTest, RefundOnlyLayoutPaysWithoutAwards) {
    const PotLayout layout = BuildPotLayout({Contributed(kA, 0, 40)});

    const auto result = SettlePots(layout, {}, 0, 6);
    ASSERT_TRUE(result.ok()) << result.error().code << ": "
                             << result.error().message;
    const SettlementResult& settlement = result.value();

    EXPECT_TRUE(settlement.awards.empty());
    EXPECT_EQ(settlement.total_pot, 0);
    EXPECT_EQ(settlement.total_awarded, 0);
    EXPECT_EQ(settlement.total_refunded, 40);

    const PlayerPayout* a = settlement.FindPayout(kA);
    ASSERT_NE(a, nullptr);
    EXPECT_EQ(a->from_pots, 0);
    EXPECT_EQ(a->refunded, 40);
    EXPECT_EQ(a->total, 40);
    ExpectBalanced(settlement);
}

TEST(SettlementTest, SoleEligiblePlayerWinsWithoutRank) {
    // A folded, so B is the only live player in the pot. No showdown rank is
    // available or needed.
    const PotLayout layout = BuildPotLayout({
        Contributed(kA, 0, 100, true),
        Contributed(kB, 1, 100),
    });
    const std::vector<PlayerHandResult> hands = {Unrated(kB, 1)};

    const auto result = SettlePots(layout, hands, 0, 6);
    ASSERT_TRUE(result.ok()) << result.error().code << ": "
                             << result.error().message;
    const SettlementResult& settlement = result.value();

    ASSERT_EQ(settlement.awards.size(), 1u);
    EXPECT_EQ(settlement.awards[0].winner_ids,
              (std::vector<std::uint64_t>{kB}));
    EXPECT_EQ(settlement.awards[0].winner_amounts,
              (std::vector<std::int64_t>{200}));

    const PlayerPayout* b = settlement.FindPayout(kB);
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(b->total, 200);
    ExpectBalanced(settlement);
}

TEST(SettlementTest, TiedWinnersSplitPotEvenly) {
    const PotLayout layout = BuildPotLayout({
        Contributed(kA, 0, 50),
        Contributed(kB, 1, 50),
        Contributed(kC, 2, 50, true),
    });
    const HandRank tie = Rank(HandCategory::Straight, {10});
    const std::vector<PlayerHandResult> hands = {
        Rated(kA, 0, tie),
        Rated(kB, 1, tie),
    };

    const auto result = SettlePots(layout, hands, 0, 6);
    ASSERT_TRUE(result.ok()) << result.error().code << ": "
                             << result.error().message;
    const SettlementResult& settlement = result.value();

    ASSERT_EQ(settlement.awards.size(), 1u);
    EXPECT_EQ(settlement.awards[0].amount, 150);
    // Button 0: odd-chip order starts at seat 1.
    EXPECT_EQ(settlement.awards[0].winner_ids,
              (std::vector<std::uint64_t>{kB, kA}));
    EXPECT_EQ(settlement.awards[0].winner_amounts,
              (std::vector<std::int64_t>{75, 75}));
    EXPECT_EQ(settlement.payouts[0].player_id, kA);
    EXPECT_EQ(settlement.payouts[0].total, 75);
    EXPECT_EQ(settlement.payouts[1].player_id, kB);
    EXPECT_EQ(settlement.payouts[1].total, 75);
    ExpectBalanced(settlement);
}

TEST(SettlementTest, OddChipStartsLeftOfTheButton) {
    const PotLayout layout =
        SinglePotLayout(100, {kA, kB, kC}, {kA, kB, kC});
    const HandRank tie = Rank(HandCategory::Flush, {14, 10, 7, 4, 2});
    const std::vector<PlayerHandResult> hands = {
        Rated(kA, 0, tie),
        Rated(kB, 1, tie),
        Rated(kC, 2, tie),
    };

    // Button 5 -> seat 0 is first clockwise winner.
    const auto result = SettlePots(layout, hands, 5, 6);
    ASSERT_TRUE(result.ok()) << result.error().code << ": "
                             << result.error().message;
    const SettlementResult& settlement = result.value();

    ASSERT_EQ(settlement.awards.size(), 1u);
    EXPECT_EQ(settlement.awards[0].winner_ids,
              (std::vector<std::uint64_t>{kA, kB, kC}));
    EXPECT_EQ(settlement.awards[0].winner_amounts,
              (std::vector<std::int64_t>{34, 33, 33}));
    EXPECT_EQ(settlement.FindPayout(kA)->total, 34);
    EXPECT_EQ(settlement.FindPayout(kB)->total, 33);
    EXPECT_EQ(settlement.FindPayout(kC)->total, 33);
    ExpectBalanced(settlement);
}

TEST(SettlementTest, OddChipOrderWrapsAroundTheTable) {
    const PotLayout layout =
        SinglePotLayout(100, {kA, kB, kC}, {kA, kB, kC});
    const HandRank tie = Rank(HandCategory::FullHouse, {9, 4});
    const std::vector<PlayerHandResult> hands = {
        Rated(kA, 3, tie),
        Rated(kB, 4, tie),
        Rated(kC, 5, tie),
    };

    // Button 4 -> order is seat 5, then 3, then 4.
    const auto result = SettlePots(layout, hands, 4, 6);
    ASSERT_TRUE(result.ok()) << result.error().code << ": "
                             << result.error().message;
    const SettlementResult& settlement = result.value();

    ASSERT_EQ(settlement.awards.size(), 1u);
    EXPECT_EQ(settlement.awards[0].winner_ids,
              (std::vector<std::uint64_t>{kC, kA, kB}));
    EXPECT_EQ(settlement.awards[0].winner_amounts,
              (std::vector<std::int64_t>{34, 33, 33}));

    ASSERT_EQ(settlement.payouts.size(), 3u);
    EXPECT_EQ(settlement.payouts[0].player_id, kA);
    EXPECT_EQ(settlement.payouts[0].total, 33);
    EXPECT_EQ(settlement.payouts[1].player_id, kB);
    EXPECT_EQ(settlement.payouts[1].total, 33);
    EXPECT_EQ(settlement.payouts[2].player_id, kC);
    EXPECT_EQ(settlement.payouts[2].total, 34);
    ExpectBalanced(settlement);
}

TEST(SettlementTest, MissingHandResultIsRejected) {
    const PotLayout layout =
        SinglePotLayout(100, {kA, kB}, {kA, kB});
    const std::vector<PlayerHandResult> hands = {
        Rated(kA, 0, Rank(HandCategory::OnePair, {9, 4})),
    };

    const auto result = SettlePots(layout, hands, 0, 6);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, "missing_hand_result");
}

TEST(SettlementTest, ContestedPotWithoutRankIsRejected) {
    const PotLayout layout =
        SinglePotLayout(100, {kA, kB}, {kA, kB});
    const std::vector<PlayerHandResult> hands = {
        Unrated(kA, 0),
        Unrated(kB, 1),
    };

    const auto result = SettlePots(layout, hands, 0, 6);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, "missing_hand_rank");
}

TEST(SettlementTest, InvalidLayoutTotalsAreRejected) {
    PotLayout layout = SinglePotLayout(100, {kA, kB}, {kA, kB});
    layout.total_pot = 90;

    const auto result = SettlePots(layout, {}, 0, 6);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, "invalid_layout");

    PotLayout refund_mismatch =
        SinglePotLayout(100, {kA, kB}, {kA, kB});
    AddRefund(refund_mismatch, kC, 2, 10);
    refund_mismatch.total_refunded = 0;
    const auto refund_result =
        SettlePots(refund_mismatch, {}, 0, 6);
    ASSERT_FALSE(refund_result.ok());
    EXPECT_EQ(refund_result.error().code, "invalid_layout");
}

TEST(SettlementTest, InvalidSeatCountIsRejected) {
    const PotLayout layout =
        SinglePotLayout(100, {kA, kB}, {kA, kB});

    const auto result = SettlePots(layout, {}, 0, 0);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, "invalid_seat_count");
}

TEST(SettlementTest, PotWithoutEligiblePlayersIsRejected) {
    const PotLayout layout = SinglePotLayout(100, {kA}, {});

    const auto result = SettlePots(layout, {}, 0, 6);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, "invalid_pot");
}

} // namespace
