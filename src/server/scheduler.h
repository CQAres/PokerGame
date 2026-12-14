#pragma once

#include <ostream>
#include <set>
#include "poker_table/table_service.h"

namespace poker::server {
class Scheduler {
public:
    Scheduler(std::ostream& archive, std::string instance, int timeout);
    const core::GameState& State() const { return table_.Engine().State(); }
    common::Json View(std::uint64_t player, std::int64_t now) const;
    void Start(std::uint64_t player, std::int64_t now);
    void Disconnect(std::uint64_t player);
    void Tick(std::int64_t now);
    table::TableService& Table() { return table_; }

private:
    std::ostream& archive_;
    table::TableService table_;
    core::Rng rng_;
    std::set<std::uint64_t> gone_;
    std::uint64_t archived_ = 0;
};

inline void Check(common::Status status) {
    if (!status) throw status.error();
}
} // namespace poker::server
