#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "common/result.h"
#include "poker_core/hand_rank.h"
#include "poker_core/pot_manager.h"

namespace poker::core {

struct PlayerHandResult {
    std::uint64_t player_id = 0;
    int seat = -1;
    HandRank rank{};
    bool has_rank = false;
};

struct PotAward {
    std::size_t pot_index = 0;
    std::int64_t amount = 0;
    // Winners in odd-chip order: clockwise starting left of the button.
    std::vector<std::uint64_t> winner_ids;
    std::vector<std::int64_t> winner_amounts; // parallel to winner_ids
};

struct PlayerPayout {
    std::uint64_t player_id = 0;
    int seat = -1;
    std::int64_t from_pots = 0;
    std::int64_t refunded = 0;
    std::int64_t total = 0;
};

struct SettlementResult {
    std::vector<PotAward> awards;      // one per pot, main pot first
    std::vector<PlayerPayout> payouts; // seat order, only non-zero payouts

    std::int64_t total_pot = 0;
    std::int64_t total_awarded = 0;
    std::int64_t total_refunded = 0;

    [[nodiscard]] const PlayerPayout* FindPayout(
        std::uint64_t player_id) const noexcept;
};

// Awards each pot to the best hand among its eligible players. Split pots
// hand out the remainder one chip at a time, clockwise from the button.
//
// Every eligible player needs a PlayerHandResult so their seat is known.
// has_rank may be false only when the player wins a pot uncontested.
common::Result<SettlementResult> SettlePots(
    const PotLayout& layout,
    const std::vector<PlayerHandResult>& hands,
    int dealer_seat,
    int seat_count);

} // namespace poker::core
