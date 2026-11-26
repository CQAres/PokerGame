#include "poker_core/pot_manager.h"

#include <algorithm>
#include <utility>

namespace poker::core {
namespace {

void AddRefund(std::vector<PotRefund>& refunds,
               const Contribution& contribution,
               std::int64_t amount) {
    if (amount <= 0) {
        return;
    }

    for (PotRefund& refund : refunds) {
        if (refund.player_id == contribution.player_id) {
            refund.amount += amount;
            return;
        }
    }

    refunds.push_back(
        PotRefund{contribution.player_id, contribution.seat, amount});
}

} // namespace

PotLayout BuildPotLayout(const std::vector<Contribution>& contributions) {
    PotLayout layout;

    std::vector<const Contribution*> paid;
    paid.reserve(contributions.size());
    for (const Contribution& contribution : contributions) {
        if (contribution.amount <= 0) {
            continue;
        }
        paid.push_back(&contribution);
        layout.total_committed += contribution.amount;
    }

    // Stable, seat-ordered output keeps pot contents reproducible regardless of
    // the caller's contribution order.
    std::sort(paid.begin(), paid.end(),
              [](const Contribution* lhs, const Contribution* rhs) {
                  if (lhs->seat != rhs->seat) {
                      return lhs->seat < rhs->seat;
                  }
                  return lhs->player_id < rhs->player_id;
              });

    std::vector<std::int64_t> levels;
    levels.reserve(paid.size());
    for (const Contribution* contribution : paid) {
        levels.push_back(contribution->amount);
    }
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());

    std::int64_t previous_level = 0;
    for (const std::int64_t level : levels) {
        const std::int64_t segment = level - previous_level;
        previous_level = level;
        if (segment <= 0) {
            continue;
        }

        std::vector<const Contribution*> contributors;
        contributors.reserve(paid.size());
        for (const Contribution* contribution : paid) {
            if (contribution->amount >= level) {
                contributors.push_back(contribution);
            }
        }

        const bool has_eligible = std::any_of(
            contributors.begin(), contributors.end(),
            [](const Contribution* contribution) {
                return !contribution->folded;
            });

        // An uncalled bet is returned. The same fallback keeps chip
        // conservation intact if a degenerate state leaves a layer with no
        // live contender at all.
        if (contributors.size() <= 1 || !has_eligible) {
            for (const Contribution* contribution : contributors) {
                AddRefund(layout.refunds, *contribution, segment);
                layout.total_refunded += segment;
            }
            continue;
        }

        Pot pot;
        pot.amount = segment * static_cast<std::int64_t>(contributors.size());
        pot.cap = level;
        pot.contributor_ids.reserve(contributors.size());
        for (const Contribution* contribution : contributors) {
            pot.contributor_ids.push_back(contribution->player_id);
            if (!contribution->folded) {
                pot.eligible_ids.push_back(contribution->player_id);
            }
        }

        layout.total_pot += pot.amount;
        layout.pots.push_back(std::move(pot));
    }

    std::sort(layout.refunds.begin(), layout.refunds.end(),
              [](const PotRefund& lhs, const PotRefund& rhs) {
                  if (lhs.seat != rhs.seat) {
                      return lhs.seat < rhs.seat;
                  }
                  return lhs.player_id < rhs.player_id;
              });

    return layout;
}

} // namespace poker::core
