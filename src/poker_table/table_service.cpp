#include "poker_table/table_service.h"

#include <limits>
#include <stdexcept>

namespace poker::table {
using common::MakeError;
using common::Status;
using core::Action;
using core::ActionKind;
using core::PlayerType;

namespace {
bool SameCommand(const Request& a, const Request& b) {
    if (a.turn_id != b.turn_id || a.choice.index() != b.choice.index()) return false;
    if (auto id = std::get_if<std::string>(&a.choice))
        return *id == std::get<std::string>(b.choice);
    auto x = std::get<Action>(a.choice);
    auto y = std::get<Action>(b.choice);
    return x.kind == y.kind && x.target_total == y.target_total;
}

Action FromCandidate(const core::ActionCandidate& c) {
    return {c.kind, c.target_total};
}
} // namespace

TableService::TableService(core::TableConfig config, std::string instance,
                           std::int64_t timeout_ms)
    : engine_(std::move(config)), instance_(std::move(instance)), timeout_(timeout_ms) {
    if (instance_.empty() || timeout_ <= 0)
        throw std::invalid_argument("instance and positive timeout required");
}

Status TableService::Seat(int seat, std::uint64_t id, PlayerType type, std::int64_t stack) {
    return engine_.SeatPlayer(seat, id, std::to_string(id), type, stack);
}

Status TableService::Start(std::int64_t now, std::optional<std::uint64_t> seed) {
    if (engine_.State().hand_id >= static_cast<std::uint64_t>(engine_.Config().hands_per_session))
        return MakeError("session_finished", "hand limit reached");
    auto seats = CaptureSeats(engine_.State());
    if (auto status = engine_.StartHand(seed); !status) return status;
    history_ = BeginHistory(engine_, seats);
    history_["instance"] = instance_;
    Advance(now);
    return Status::Ok();
}

void TableService::Advance(std::int64_t now) {
    turn_.reset();
    const auto& s = engine_.State();
    if (s.hand_finished) return;
    const auto player = s.players.at(s.acting_seat).id;
    auto id = instance_ + "/" + std::to_string(s.hand_id) + "/" + std::to_string(s.action_seq);
    constexpr auto max_time = std::numeric_limits<std::int64_t>::max();
    const auto deadline = now > max_time - timeout_ ? max_time : now + timeout_;
    turn_ = Turn{id, player, deadline, engine_.GetLegalActions(player).value()};
}

Status TableService::Apply(Action action, std::int64_t now) {
    const auto player = turn_->player;
    auto result = engine_.ApplyAction(player, action);
    if (!result) return result.error();
    RecordAction(history_, engine_, player, action);
    Advance(now);
    return Status::Ok();
}

common::Result<std::uint64_t> TableService::Submit(const Request& request, std::int64_t now) {
    if (request.request_id.empty()) return MakeError("missing_id", "request_id required");
    auto key = std::make_pair(request.player, request.request_id);
    auto prior = receipts_.find(key);
    if (prior != receipts_.end()) {
        if (!SameCommand(prior->second.request, request))
            return MakeError("request_conflict", "request_id reused");
        return prior->second.version;
    }
    if (!turn_ || request.turn_id != turn_->id || request.player != turn_->player)
        return MakeError("stale_turn", "decision no longer available");
    if (now >= turn_->deadline_ms) {
        if (auto status = Fallback(now); !status) return status.error();
        return MakeError("expired", "timeout action applied");
    }
    Action action;
    if (auto id = std::get_if<std::string>(&request.choice)) {
        auto candidate = turn_->legal.Find(*id);
        if (!candidate) return MakeError("invalid_choice", "unknown candidate");
        action = FromCandidate(*candidate);
    } else {
        if (engine_.State().FindPlayerById(request.player)->type != PlayerType::Human)
            return MakeError("candidate_required", "bots must choose a candidate");
        action = std::get<Action>(request.choice);
    }
    if (auto status = Apply(action, now); !status) return status.error();
    auto version = engine_.State().state_version;
    receipts_.emplace(key, Receipt{request, version});
    return version;
}

Status TableService::Fallback(std::int64_t now) {
    return Apply({turn_->legal.can_check ? ActionKind::Check : ActionKind::Fold}, now);
}

Status TableService::Disconnected(std::uint64_t player, std::int64_t now) {
    if (!turn_ || turn_->player != player) return Status::Ok();
    return Fallback(now);
}

Status TableService::Expire(const std::string& turn, std::int64_t now) {
    if (!turn_ || turn_->id != turn || now < turn_->deadline_ms) return Status::Ok();
    return Fallback(now);
}

Status TableService::AgentFailed(const std::string& turn, std::int64_t now) {
    if (!turn_ || turn_->id != turn) return Status::Ok();
    if (engine_.State().FindPlayerById(turn_->player)->type != PlayerType::Llm)
        return MakeError("wrong_actor", "not an agent decision");
    return Fallback(now);
}

Status TableService::PlayBot(core::Rng& rng, std::int64_t now) {
    if (!turn_) return MakeError("no_turn", "no pending decision");
    const auto type = engine_.State().FindPlayerById(turn_->player)->type;
    if (type != PlayerType::Rule && type != PlayerType::Random)
        return MakeError("wrong_actor", "not a local bot");
    if (now >= turn_->deadline_ms) return Fallback(now);
    if (type == PlayerType::Random) {
        const auto& choices = turn_->legal.candidates;
        return Apply(FromCandidate(choices[rng.UniformIndex(choices.size())]), now);
    }
    if (turn_->legal.can_call && turn_->legal.to_call <= engine_.State().big_blind)
        return Apply({ActionKind::Call}, now);
    return Fallback(now);
}

common::Json TableService::Snapshot(std::uint64_t viewer) const {
    const auto& s = engine_.State();
    common::Json out = {{"instance", instance_}, {"hand_id", s.hand_id},
                        {"state_version", s.state_version}, {"finished", s.hand_finished},
                        {"street", core::StreetName(s.street)}, {"pot", s.TotalPot()},
                        {"acting_seat", s.acting_seat}, {"button", s.dealer_seat},
                        {"board", common::Json::array()}, {"legal_actions", common::Json::array()}};
    for (auto card : s.board) out["board"].push_back(core::ToString(card));
    for (const auto& p : s.players) {
        auto holes = common::Json::array();
        if (p.cards_visible || p.id == viewer)
            for (auto card : p.hole_cards) holes.push_back(core::ToString(card));
        out["players"].push_back({{"seat", p.seat}, {"id", p.id}, {"stack", p.stack},
                                  {"folded", p.folded}, {"committed", p.committed_round},
                                  {"sitting_out", p.sitting_out}, {"all_in", p.all_in},
                                  {"hole_cards", holes}});
    }
    if (turn_ && viewer == turn_->player) {
        out["turn_id"] = turn_->id;
        out["to_call"] = turn_->legal.to_call;
        out["can_raise"] = turn_->legal.can_raise;
        out["min_raise_to"] = turn_->legal.min_raise_to;
        out["max_raise_to"] = turn_->legal.max_raise_to;
        for (const auto& c : turn_->legal.candidates)
            out["legal_actions"].push_back({{"action_id", c.action_id},
                {"kind", core::ActionKindName(c.kind)}, {"amount", c.amount},
                {"target_total", c.target_total}, {"all_in", c.is_all_in}});
    }
    return out;
}

} // namespace poker::table
