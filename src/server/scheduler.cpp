#include "server/scheduler.h"
#include <algorithm>

namespace poker::server {
Scheduler::Scheduler(std::ostream& archive, std::string instance, int timeout)
    : archive_(archive), table_({}, std::move(instance), timeout) {
    for (int seat = 2; seat < 6; ++seat)
        Check(table_.Seat(seat, seat + 1, core::PlayerType::Rule));
}

void Scheduler::Disconnect(std::uint64_t player) {
    if (State().FindPlayerById(player)) gone_.insert(player);
}

void Scheduler::Start(std::uint64_t id, std::int64_t now) {
    if (State().hand_finished && archived_ != State().hand_id)
        throw common::MakeError("settling", "wait for archive");
    auto player = State().FindPlayerById(id);
    if (!player || player->sitting_out || player->stack == 0)
        throw common::MakeError("inactive", "sit in or rebuy");
    Check(table_.Start(now));
}

common::Json Scheduler::View(std::uint64_t viewer, std::int64_t now) const {
    auto view = table_.Snapshot(viewer);
    view["action_seq"] = State().action_seq;
    view["small_blind_seat"] = State().small_blind_seat;
    view["big_blind_seat"] = State().big_blind_seat;
    view["your_player_id"] = viewer;
    if (auto player = State().FindPlayerById(viewer)) view["your_seat"] = player->seat;
    const auto& turn = table_.Pending();
    if (turn)
        view["remaining_ms"] = std::max<std::int64_t>(0, turn->deadline_ms - now);
    if (State().hand_finished && State().hand_id) {
        for (const auto& p : table_.Engine().LastResult().settlement.payouts)
            view["payouts"].push_back({{"id", p.player_id}, {"won", p.from_pots},
                                      {"refund", p.refunded}});
    }
    return view;
}

void Scheduler::Tick(std::int64_t now) {
    if (table_.Pending()) {
        auto turn = *table_.Pending();
        if (gone_.count(turn.player)) Check(table_.Disconnected(turn.player, now));
        else if (now >= turn.deadline_ms) Check(table_.Expire(turn.id, now));
        else if (State().FindPlayerById(turn.player)->type == core::PlayerType::Rule)
            Check(table_.PlayBot(rng_, now));
    }
    if (!State().hand_finished) return;
    if (archived_ != State().hand_id) {
        archive_ << table_.History().dump() << std::endl;
        if (!archive_) throw std::runtime_error("archive write failed");
        archived_ = State().hand_id;
    }
    for (auto id : gone_) Check(table_.Leave(id));
    gone_.clear();
}

} // namespace poker::server
