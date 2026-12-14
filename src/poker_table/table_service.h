#pragma once

#include <map>
#include <optional>
#include <string>
#include <variant>

#include "poker_table/history.h"

namespace poker::table {

struct Request {
    std::uint64_t player;
    std::string request_id;
    std::string turn_id;
    std::variant<std::string, core::Action> choice;
};

struct Turn {
    std::string id;
    std::uint64_t player;
    std::int64_t deadline_ms;
    core::LegalActions legal;
};

// Single writer. All times are milliseconds on the same monotonic clock.
class TableService {
public:
    TableService(core::TableConfig config, std::string instance,
                 std::int64_t timeout_ms = 60000);
    common::Status Seat(int seat, std::uint64_t id, core::PlayerType type,
                        std::int64_t stack = -1);
    common::Status Leave(std::uint64_t id) { return engine_.RemovePlayer(id); }
    common::Status SitOut(std::uint64_t id, bool out) { return engine_.SetSittingOut(id, out); }
    common::Status Rebuy(std::uint64_t id) { return engine_.Rebuy(id); }
    common::Status Start(std::int64_t now, std::optional<std::uint64_t> seed = std::nullopt);
    common::Result<std::uint64_t> Submit(const Request& request, std::int64_t now);
    common::Status Expire(const std::string& turn, std::int64_t now);
    common::Status Disconnected(std::uint64_t player, std::int64_t now);
    common::Status AgentFailed(const std::string& turn, std::int64_t now);
    common::Status PlayBot(core::Rng& rng, std::int64_t now);
    common::Json Snapshot(std::uint64_t viewer) const;

    const std::optional<Turn>& Pending() const { return turn_; }
    const core::GameEngine& Engine() const { return engine_; }
    const common::Json& History() const { return history_; }

private:
    struct Receipt {
        Request request;
        std::uint64_t version;
    };
    void Advance(std::int64_t now);
    common::Status Apply(core::Action action, std::int64_t now);
    common::Status Fallback(std::int64_t now);

    core::GameEngine engine_;
    std::string instance_;
    std::int64_t timeout_;
    std::optional<Turn> turn_;
    std::map<std::pair<std::uint64_t, std::string>, Receipt> receipts_;
    common::Json history_;
};

} // namespace poker::table
