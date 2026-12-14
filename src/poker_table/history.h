#pragma once

#include "common/json.h"
#include "poker_core/game_engine.h"

namespace poker::table {

// Private server data. Never use a history object as a client snapshot.
common::Json BeginHistory(const core::GameEngine& engine, const common::Json& seats);
common::Json CaptureSeats(const core::GameState& state);
void RecordAction(common::Json& history, const core::GameEngine& engine,
                  std::uint64_t player, core::Action action);
common::Status Replay(const common::Json& history);

} // namespace poker::table
