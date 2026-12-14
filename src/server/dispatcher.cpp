#include "server/dispatcher.h"

namespace poker::server {
using common::Json;
namespace {
std::string Field(const Json& object, const char* key) {
    auto value = object.at(key).get<std::string>();
    if (value.empty() || value.size() > 128) throw std::invalid_argument(key);
    return value;
}

std::int64_t Amount(const Json& value) {
    if (!value.is_number_integer() || value < 0 || value > core::kMaxTableChips)
        throw std::invalid_argument("expected nonnegative chip amount");
    return value.get<std::int64_t>();
}

table::Request ParseAction(std::uint64_t player, const std::string& id, const Json& data) {
    if (data.contains("action_id") == data.contains("action"))
        throw std::invalid_argument("provide one action");
    auto turn = Field(data, "turn_id");
    if (data.contains("action_id")) return {player, id, turn, Field(data, "action_id")};
    const auto& action = data.at("action");
    auto kind = Field(action, "kind");
    using K = core::ActionKind;
    for (auto k : {K::Fold, K::Check, K::Call, K::AllIn, K::BetTo, K::RaiseTo}) {
        if (kind != core::ActionKindName(k)) continue;
        bool sized = k == K::BetTo || k == K::RaiseTo;
        if (sized != action.contains("target_total")) throw std::invalid_argument("target_total");
        return {player, id, turn, core::Action{k, sized ? Amount(action.at("target_total")) : 0}};
    }
    throw std::invalid_argument("unknown action");
}

} // namespace

Json Dispatcher::Reply(Session& peer, const Json& message, std::int64_t now) {
    Json reply = {{"v", 1}, {"ok", false}, {"request_id", ""}};
    try {
        auto id = Field(message, "request_id");
        reply["request_id"] = id;
        if (message.at("v") != 1 || !message.at("data").is_object())
            throw std::invalid_argument("invalid envelope");
        reply["data"] = Dispatch(peer, Field(message, "type"), id, message.at("data"), now);
        reply["ok"] = true;
    } catch (const common::Error& e) {
        reply["error"] = {{"code", e.code}, {"message", e.message}};
    } catch (const std::exception&) {
        reply["error"] = {{"code", "invalid_request"}, {"message", "check v1 fields"}};
    }
    return reply;
}

Json Dispatcher::Dispatch(Session& peer, const std::string& type, const std::string& id,
                          const Json& data, std::int64_t now) {
    if (type == "ping") return {{"pong", true}};
    if (type == "login") {
        if (!peer.name.empty()) throw common::MakeError("already_logged_in", "already logged in");
        peer.name = Field(data, "name");
        return {{"player_id", peer.id}, {"name", peer.name}};
    }
    if (peer.name.empty()) throw common::MakeError("login_required", "login first");
    if (type == "get_state") return game_.View(peer.id, now);
    if (type == "join_table") {
        int seat = game_.State().players[0].IsSeated() ? 1 : 0;
        if (data.contains("seat") && !data.at("seat").is_null()) {
            auto requested = Amount(data.at("seat"));
            if (requested > 1) throw common::MakeError("invalid_seat", "human seats are 0 and 1");
            seat = static_cast<int>(requested);
        }
        Check(game_.Table().Seat(seat, peer.id, core::PlayerType::Human));
        return {{"seat", seat}};
    }
    auto player = game_.State().FindPlayerById(peer.id);
    if (!player) throw common::MakeError("join_required", "join first");
    if (type == "action") {
        auto result = game_.Table().Submit(ParseAction(peer.id, id, data), now);
        if (!result) throw result.error();
        return {{"state_version", result.value()}};
    }
    if (type == "start") {
        if (!data.empty()) throw std::invalid_argument("start accepts no arguments");
        game_.Start(peer.id, now);
    } else if (type == "leave_table") Check(game_.Table().Leave(peer.id));
    else if (type == "rebuy") Check(game_.Table().Rebuy(peer.id));
    else if (type == "sit_in" || type == "sit_out") Check(game_.Table().SitOut(peer.id, type == "sit_out"));
    else throw common::MakeError("unknown_command", "unknown command");
    return {{"state_version", game_.State().state_version}};
}

} // namespace poker::server
