#pragma once

#include <cstdint>
#include <vector>

namespace poker::core {

// A player's total contribution to the current hand, including blinds and
// chips collected on earlier streets.
struct Contribution {
    std::uint64_t player_id = 0;
    int seat = -1;
    std::int64_t amount = 0;
    bool folded = false;
};

// One layer of the pot. The main pot comes first, then side pots in ascending
// contribution order.
struct Pot {
    std::int64_t amount = 0;
    std::int64_t cap = 0;                       // contribution level of the layer
    std::vector<std::uint64_t> contributor_ids; // everyone who paid into it
    std::vector<std::uint64_t> eligible_ids;    // non-folded contributors
};

// Chips that are not contested and go back to their owner.
struct PotRefund {
    std::uint64_t player_id = 0;
    int seat = -1;
    std::int64_t amount = 0;
};

struct PotLayout {
    std::vector<Pot> pots; // main pot first
    std::vector<PotRefund> refunds;
    std::int64_t total_committed = 0;
    std::int64_t total_pot = 0;
    std::int64_t total_refunded = 0;
};

// Splits per-hand contributions into a main pot and side pots.
//
// Contributions are layered by amount. Folded players keep paying into every
// layer they reached but never appear in eligible_ids. A layer with a single
// contributor is an uncalled bet and is returned instead of becoming a pot.
// Output is deterministic: layers ascend by cap, ids follow seat order.
PotLayout BuildPotLayout(const std::vector<Contribution>& contributions);

} // namespace poker::core
