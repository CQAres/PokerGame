#include <gtest/gtest.h>
#include <sstream>
#include "server/dispatcher.h"
#include "client/table_view.h"

TEST(Client, CountdownDoesNotExtendOnRepeatedSnapshots) {
    poker::client::Countdown clock;
    poker::common::Json v{{"instance", "test"}, {"hand_id", 1}, {"acting_seat", 0},
                          {"action_seq", 0}, {"remaining_ms", 2500}};
    clock.Update(v, 100);
    EXPECT_EQ(clock.Seconds(100), 3);
    clock.Update(v, 1300);
    EXPECT_EQ(clock.Seconds(1300), 2);
    EXPECT_EQ(clock.Seconds(2800), 0);
    v["action_seq"] = 2;
    clock.Update(v, 3000);
    EXPECT_EQ(clock.Seconds(3000), 3);
    v.erase("remaining_ms");
    clock.Update(v, 3100);
    EXPECT_EQ(clock.Seconds(3100), -1);
}

TEST(Client, RotatesHeroAndPreservesPrivacyInBothLayouts) {
    std::ostringstream archive;
    poker::server::Scheduler game(archive, "view", 60000);
    ASSERT_TRUE(game.Table().Seat(1, 100, poker::core::PlayerType::Human));
    game.Start(100, 0);
    auto view = game.View(100, 1000);
    auto wide = poker::client::Render(view, 59, 90, false);
    EXPECT_LT(wide.find("S4"), wide.find("BOARD"));
    EXPECT_GT(wide.find("S1 YOU"), wide.find("BOARD"));
    EXPECT_NE(wide.find("59s"), std::string::npos);
    for (int width : {60, 90}) {
        auto text = poker::client::Render(view, 59, width, false);
        EXPECT_NE(text.find("[##]"), std::string::npos);
        for (const auto& card : view.at("players")[1].at("hole_cards"))
            EXPECT_NE(text.find(card.get<std::string>()), std::string::npos);
        for (int i = 0; i < 6; ++i)
            EXPECT_NE(text.find("S" + std::to_string(i)), std::string::npos);
    }
}

TEST(Server, DispatchAndTimeoutWithoutSockets) {
    using namespace poker::server;
    using poker::common::Json;
    std::ostringstream log;
    Scheduler game(log, "fixture", 3000);
    Dispatcher dispatcher(game);
    Session peer{100, {}};
    auto send = [&](std::string type, Json data = Json::object()) {
        return dispatcher.Reply(peer, {{"v", 1}, {"request_id", type},
                                       {"type", type}, {"data", data}}, 100);
    };
    EXPECT_FALSE(send("start").at("ok").get<bool>());
    ASSERT_TRUE(send("login", {{"name", "Ada"}}).at("ok").get<bool>());
    ASSERT_TRUE(send("join_table").at("ok").get<bool>());
    ASSERT_TRUE(send("start").at("ok").get<bool>());
    for (int i = 0; i < 6 && !game.View(100, 100).contains("turn_id"); ++i) game.Tick(100);
    ASSERT_TRUE(game.View(100, 100).contains("turn_id"));
    auto other = game.View(200, 1100);
    EXPECT_EQ(other.at("remaining_ms"), 2000);
    EXPECT_FALSE(other.contains("turn_id"));
    EXPECT_TRUE(other.at("legal_actions").empty());
    auto seq = game.State().action_seq;
    game.Tick(3099);
    EXPECT_EQ(game.State().action_seq, seq);
    game.Tick(3100);
    EXPECT_EQ(game.State().action_seq, seq + 1);
    for (int i = 0; i < 40; ++i) game.Tick(3200 + i);
    ASSERT_TRUE(game.State().hand_finished);
    EXPECT_TRUE(poker::table::Replay(Json::parse(log.str())));
}
