#include "poker_core/settlement.h"

#include <algorithm>

namespace poker::core {
namespace {

const PlayerHandResult* FindHand(const std::vector<PlayerHandResult>& hands,
                                 std::uint64_t player_id) {
    for (const PlayerHandResult& hand : hands) {
        if (hand.player_id == player_id) {
            return &hand;
        }
    }
    return nullptr;
}

int NormalizeSeat(int seat, int seat_count) {
    return ((seat % seat_count) + seat_count) % seat_count;
}

int ClockwiseDistance(int seat, int start_seat, int seat_count) {
    return NormalizeSeat(seat - start_seat, seat_count);
}

PlayerPayout& PayoutFor(std::vector<PlayerPayout>& payouts,
                        std::uint64_t player_id,
                        int seat) {
    for (PlayerPayout& payout : payouts) {
        if (payout.player_id == player_id) {
            return payout;
        }
    }

    payouts.push_back(PlayerPayout{player_id, seat, 0, 0, 0});
    return payouts.back();
}

} // namespace

const PlayerPayout* SettlementResult::FindPayout(
    std::uint64_t player_id) const noexcept {
    for (const PlayerPayout& payout : payouts) {
        if (payout.player_id == player_id) {
            return &payout;
        }
    }
    return nullptr;
}

common::Result<SettlementResult> SettlePots(
    const PotLayout& layout,
    const std::vector<PlayerHandResult>& hands,
    int dealer_seat,
    int seat_count) {
    if (seat_count <= 0) {
        return common::MakeError("invalid_seat_count",
                                 "seat count must be positive");
    }

    std::int64_t pot_sum = 0;
    for (const Pot& pot : layout.pots) {
        pot_sum += pot.amount;
    }
    std::int64_t refund_sum = 0;
    for (const PotRefund& refund : layout.refunds) {
        refund_sum += refund.amount;
    }
    if (pot_sum != layout.total_pot || refund_sum != layout.total_refunded) {
        return common::MakeError("invalid_layout",
                                 "pot totals do not match the layout");
    }

    SettlementResult result;
    result.total_pot = layout.total_pot;
    result.total_refunded = layout.total_refunded;

    const int start_seat =
        NormalizeSeat(dealer_seat + 1, seat_count); // seat left of the button

    std::vector<PlayerPayout> payouts;

    for (std::size_t index = 0; index < layout.pots.size(); ++index) {
        const Pot& pot = layout.pots[index];
        if (pot.eligible_ids.empty()) {
            return common::MakeError("invalid_pot",
                                     "pot has no eligible players");
        }

        std::vector<const PlayerHandResult*> eligible;
        eligible.reserve(pot.eligible_ids.size());
        for (const std::uint64_t player_id : pot.eligible_ids) {
            const PlayerHandResult* hand = FindHand(hands, player_id);
            if (hand == nullptr) {
                return common::MakeError(
                    "missing_hand_result",
                    "no hand result for player " + std::to_string(player_id));
            }
            eligible.push_back(hand);
        }

        std::vector<const PlayerHandResult*> winners;
        if (eligible.size() == 1) {
            winners.push_back(eligible.front());
        } else {
            for (const PlayerHandResult* hand : eligible) {
                if (!hand->has_rank) {
                    return common::MakeError(
                        "missing_hand_rank",
                        "contested pot requires a ranked hand for player " +
                            std::to_string(hand->player_id));
                }
            }

            const PlayerHandResult* best = eligible.front();
            for (const PlayerHandResult* hand : eligible) {
                if (hand->rank > best->rank) {
                    best = hand;
                }
            }
            for (const PlayerHandResult* hand : eligible) {
                if (hand->rank == best->rank) {
                    winners.push_back(hand);
                }
            }
        }

        std::sort(winners.begin(), winners.end(),
                  [start_seat, seat_count](const PlayerHandResult* lhs,
                                           const PlayerHandResult* rhs) {
                      return ClockwiseDistance(lhs->seat, start_seat,
                                               seat_count) <
                             ClockwiseDistance(rhs->seat, start_seat,
                                               seat_count);
                  });

        const std::int64_t winner_count =
            static_cast<std::int64_t>(winners.size());
        const std::int64_t base = pot.amount / winner_count;
        const std::int64_t remainder = pot.amount % winner_count;

        PotAward award;
        award.pot_index = index;
        award.amount = pot.amount;
        award.winner_ids.reserve(winners.size());
        award.winner_amounts.reserve(winners.size());

        for (std::size_t i = 0; i < winners.size(); ++i) {
            const std::int64_t share =
                base + (static_cast<std::int64_t>(i) < remainder ? 1 : 0);
            award.winner_ids.push_back(winners[i]->player_id);
            award.winner_amounts.push_back(share);

            PlayerPayout& payout =
                PayoutFor(payouts, winners[i]->player_id, winners[i]->seat);
            payout.from_pots += share;
        }

        result.total_awarded += pot.amount;
        result.awards.push_back(std::move(award));
    }

    for (const PotRefund& refund : layout.refunds) {
        PlayerPayout& payout =
            PayoutFor(payouts, refund.player_id, refund.seat);
        payout.refunded += refund.amount;
    }

    std::int64_t paid_out = 0;
    for (PlayerPayout& payout : payouts) {
        payout.total = payout.from_pots + payout.refunded;
        paid_out += payout.total;
    }
    if (paid_out != result.total_awarded + result.total_refunded) {
        return common::MakeError("settlement_mismatch",
                                 "payouts do not add up to the pot");
    }

    std::sort(payouts.begin(), payouts.end(),
              [](const PlayerPayout& lhs, const PlayerPayout& rhs) {
                  if (lhs.seat != rhs.seat) {
                      return lhs.seat < rhs.seat;
                  }
                  return lhs.player_id < rhs.player_id;
              });

    result.payouts = std::move(payouts);
    return result;
}

} // namespace poker::core
