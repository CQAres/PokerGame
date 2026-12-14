#include "poker_table/history.h"

#include <stdexcept>
#include <string>

namespace poker::table {
using common::Json;
using common::MakeError;

namespace {
Json Cards(const std::vector<core::Card>& cards) {
    auto out = Json::array();
    for (auto card : cards) out.push_back(core::ToString(card));
    return out;
}

Json Checkpoint(const core::GameEngine& engine) {
    const auto& s = engine.State();
    Json out = {{"seq", s.action_seq}, {"street", core::StreetName(s.street)},
                {"board", Cards(s.board)}, {"burn", Cards(s.burn_cards)},
                {"actor", s.acting_seat}, {"bet", s.current_bet},
                {"pot", s.TotalPot()}, {"finished", s.hand_finished}};
    for (const auto& p : s.players) {
        out["stacks"].push_back(p.stack);
        out["committed"].push_back(p.committed_hand);
    }
    if (s.hand_finished) {
        const auto& result = engine.LastResult().settlement;
        for (const auto& a : result.awards) {
            out["awards"].push_back({{"pot", a.pot_index}, {"amount", a.amount},
                                     {"winners", a.winner_ids}, {"shares", a.winner_amounts}});
        }
        for (const auto& p : result.payouts) {
            out["payouts"].push_back({{"player", p.player_id}, {"won", p.from_pots},
                                      {"refund", p.refunded}});
        }
    }
    return out;
}

void Check(common::Status status) {
    if (!status) throw std::runtime_error(status.error().message);
}
} // namespace

Json CaptureSeats(const core::GameState& state) {
    auto seats = Json::array();
    for (const auto& p : state.players) {
        if (!p.IsSeated()) continue;
        seats.push_back({{"seat", p.seat}, {"id", p.id}, {"stack", p.stack},
                         {"out", p.sitting_out}});
    }
    return seats;
}

Json BeginHistory(const core::GameEngine& engine, const Json& seats) {
    const auto& s = engine.State();
    Json history = {{"format", 1}, {"rules", 1}, {"shuffle", 1},
                    {"hand_id", s.hand_id}, {"hand_seed", s.hand_seed},
                    {"button", s.dealer_seat}, {"seat_count", s.players.size()},
                    {"sb", s.small_blind}, {"bb", s.big_blind}, {"seats", seats},
                    {"initial", Checkpoint(engine)}, {"actions", Json::array()}};
    for (const auto& p : s.players) history["holes"].push_back(Cards(p.hole_cards));
    return history;
}

void RecordAction(Json& history, const core::GameEngine& engine,
                  std::uint64_t player, core::Action action) {
    history["actions"].push_back({{"player", player}, {"kind", core::ActionKindName(action.kind)},
                                  {"target", action.target_total}, {"after", Checkpoint(engine)}});
}

common::Status Replay(const Json& history) {
    std::size_t step = 0;
    try {
        if (history.at("format") != 1 || history.at("rules") != 1 ||
            history.at("shuffle") != 1 || !history.at("actions").is_array() ||
            !history.at("seats").is_array()) {
            return MakeError("unsupported_history", "invalid format or version");
        }
        core::TableConfig config;
        config.seed = 1;
        config.seat_count = history.at("seat_count").get<int>();
        config.first_button_seat = history.at("button").get<int>();
        config.small_blind = history.at("sb").get<std::int64_t>();
        config.big_blind = history.at("bb").get<std::int64_t>();
        core::GameEngine engine(config);
        for (const auto& seat : history.at("seats")) {
            auto id = seat.at("id").get<std::uint64_t>();
            Check(engine.SeatPlayer(seat.at("seat").get<int>(), id, "",
                                    core::PlayerType::Human, seat.at("stack").get<std::int64_t>()));
            Check(engine.SetSittingOut(id, seat.at("out").get<bool>()));
        }
        auto seats = CaptureSeats(engine.State());
        Check(engine.StartHand(history.at("hand_seed").get<std::uint64_t>()));
        auto expected = BeginHistory(engine, seats);
        expected["hand_id"] = history.at("hand_id");
        for (auto it = expected.begin(); it != expected.end(); ++it) {
            if (it.key() != "actions" && it.value() != history.at(it.key()))
                throw std::runtime_error("initial mismatch: " + it.key());
        }
        for (const auto& entry : history.at("actions")) {
            ++step;
            core::Action action;
            using K = core::ActionKind;
            bool found = false;
            for (K k : {K::Fold, K::Check, K::Call, K::BetTo, K::RaiseTo, K::AllIn}) {
                if (entry.at("kind") == core::ActionKindName(k)) {
                    action.kind = k;
                    found = true;
                    break;
                }
            }
            if (!found) throw std::runtime_error("unknown action");
            action.target_total = entry.at("target").get<std::int64_t>();
            auto result = engine.ApplyAction(entry.at("player").get<std::uint64_t>(), action);
            if (!result) throw std::runtime_error(result.error().message);
            if (Checkpoint(engine) != entry.at("after"))
                throw std::runtime_error("checkpoint mismatch");
        }
        if (!engine.IsHandFinished()) throw std::runtime_error("incomplete hand");
        return common::Status::Ok();
    } catch (const std::exception& ex) {
        return MakeError("replay_failed", "step " + std::to_string(step) + ": " + ex.what());
    }
}

} // namespace poker::table
