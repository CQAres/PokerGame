#include <gtest/gtest.h>

#include "poker_table/table_service.h"

namespace {
using namespace poker::table;
using namespace poker::core;

TableService HeadsUp(PlayerType first = PlayerType::Human) {
    TableConfig config;
    config.seed = 17;
    config.hands_per_session = 2;
    TableService table(config, "test", 100);
    EXPECT_TRUE(table.Seat(0, 1, first));
    EXPECT_TRUE(table.Seat(1, 2, PlayerType::Human));
    EXPECT_TRUE(table.Start(0));
    return table;
}

TEST(Table, DelayedChoiceAndRetriesCannotAffectNextStreet) {
    auto table = HeadsUp();
    const Request call{1, "call", table.Pending()->id, "a2"};
    auto result = table.Submit(call, 1);
    ASSERT_TRUE(result);
    ASSERT_TRUE(table.Submit({2, "check", table.Pending()->id, "a2"}, 2));
    ASSERT_TRUE(table.Submit({2, "flop", table.Pending()->id, "a2"}, 3));
    ASSERT_EQ(table.Pending()->player, 1u);
    auto version = table.Engine().State().state_version;
    EXPECT_EQ(table.Submit(call, 4).value(), result.value());
    EXPECT_FALSE(table.Submit({1, "call", call.turn_id, "a1"}, 4));
    EXPECT_FALSE(table.Submit({1, "late", call.turn_id, "a2"}, 4));
    EXPECT_EQ(table.Engine().State().state_version, version);
    EXPECT_TRUE(table.Expire(call.turn_id, 200));
    EXPECT_EQ(table.Engine().State().state_version, version);
}

TEST(Table, TimeoutWinsAtDeadlineAndLateCallbacksDoNothing) {
    auto table = HeadsUp(PlayerType::Llm);
    auto id = table.Pending()->id;
    EXPECT_FALSE(table.Submit({1, "x", id, Action{ActionKind::Call}}, 1));
    EXPECT_TRUE(table.Expire(id, 99));
    EXPECT_FALSE(table.Submit({1, "y", id, "a2"}, 100));
    EXPECT_TRUE(table.AgentFailed(id, 101));
    EXPECT_TRUE(table.Expire(id, 102));
    EXPECT_FALSE(table.Pending());
    EXPECT_EQ(table.Engine().State().action_seq, 1u);
    EXPECT_TRUE(Replay(table.History()));
}

TEST(Table, AgentSuccessBeforeFailureOrTimer) {
    auto table = HeadsUp(PlayerType::Llm);
    auto id = table.Pending()->id;
    ASSERT_TRUE(table.Submit({1, "x", id, "a2"}, 99));
    ASSERT_TRUE(table.AgentFailed(id, 100));
    ASSERT_TRUE(table.Expire(id, 200));
    EXPECT_EQ(table.Pending()->player, 2u);
    EXPECT_EQ(table.Engine().State().action_seq, 1u);
}

TEST(Table, SecondHandAndTamperDetection) {
    auto table = HeadsUp();
    ASSERT_TRUE(table.Submit({1, "fold", table.Pending()->id, "a1"}, 2));
    ASSERT_TRUE(table.Start(5));
    auto id = table.Pending()->id;
    EXPECT_FALSE(table.Submit({2, "bad", id, Action{ActionKind::RaiseTo, 11}}, 6));
    ASSERT_TRUE(table.Submit({2, "ok", id, Action{ActionKind::RaiseTo, 30}}, 7));
    ASSERT_TRUE(table.Submit({1, "done", table.Pending()->id, "a1"}, 8));
    auto record = poker::common::Json::parse(table.History().dump());
    EXPECT_EQ(record["button"], 1);
    EXPECT_TRUE(Replay(record));
    record["actions"][0]["after"]["pot"] = -1;
    auto error = Replay(record);
    ASSERT_FALSE(error);
    EXPECT_NE(error.error().message.find("step 1"), std::string::npos);
    EXPECT_FALSE(table.Start(10));
}

TEST(Table, NoActionAndRebuy) {
    TableService table({}, "zero");
    ASSERT_TRUE(table.Seat(0, 1, PlayerType::Rule, 5));
    ASSERT_TRUE(table.Seat(1, 2, PlayerType::Rule, 5));
    ASSERT_TRUE(table.Seat(2, 3, PlayerType::Rule, 0));
    ASSERT_TRUE(table.Start(0, 0));
    EXPECT_FALSE(table.Pending());
    EXPECT_TRUE(table.History()["actions"].empty());
    EXPECT_TRUE(Replay(table.History()));
    EXPECT_TRUE(table.Rebuy(3));
    EXPECT_FALSE(table.Rebuy(3));
}

TEST(Table, ViewsArePrivate) {
    auto table = HeadsUp();
    auto hero = table.Snapshot(1);
    auto observer = table.Snapshot(42);
    EXPECT_FALSE(hero["legal_actions"].empty());
    EXPECT_TRUE(observer["legal_actions"].empty());
    EXPECT_FALSE(observer.contains("turn_id"));
    EXPECT_FALSE(hero.contains("hand_seed"));
    EXPECT_EQ(hero["players"][0]["hole_cards"].size(), 2u);
    EXPECT_TRUE(hero["players"][1]["hole_cards"].empty());
    EXPECT_TRUE(observer["players"][0]["hole_cards"].empty());
}

TEST(Table, BetweenHandChangesAdvanceTheSnapshotVersion) {
    TableService table({}, "changes");
    ASSERT_TRUE(table.Seat(0, 1, PlayerType::Human, 0));
    auto version = table.Engine().State().state_version;
    ASSERT_TRUE(table.Rebuy(1));
    ASSERT_TRUE(table.SitOut(1, true));
    ASSERT_TRUE(table.SitOut(1, true));
    EXPECT_EQ(table.Engine().State().state_version, version + 2);
    ASSERT_TRUE(table.Leave(1));
    EXPECT_EQ(table.Engine().State().state_version, version + 3);
}

TEST(Table, FailureBeforeTimeoutConsumesOneDecision) {
    auto table = HeadsUp(PlayerType::Llm);
    const auto id = table.Pending()->id;
    ASSERT_TRUE(table.AgentFailed(id, 10));
    EXPECT_FALSE(table.Submit({1, "late", id, "a2"}, 11));
    EXPECT_TRUE(table.Expire(id, 100));
    EXPECT_EQ(table.Engine().State().action_seq, 1u);
    EXPECT_TRUE(Replay(table.History()));
}

TEST(Table, MultiPotRefundAndReplay) {
    TableService table({}, "pots");
    for (int i = 0; i < 3; ++i)
        ASSERT_TRUE(table.Seat(i, i + 1, PlayerType::Human, 300 - i * 100));
    ASSERT_TRUE(table.Start(0, 23));
    for (int i = 1; i <= 3; ++i) {
        ASSERT_TRUE(table.Submit({static_cast<std::uint64_t>(i), "all", table.Pending()->id,
                                  Action{ActionKind::AllIn}}, i));
    }
    EXPECT_EQ(table.Engine().LastResult().layout.pots.size(), 2u);
    EXPECT_EQ(table.Engine().LastResult().layout.total_refunded, 100);
    EXPECT_TRUE(Replay(table.History()));
}
} // namespace
