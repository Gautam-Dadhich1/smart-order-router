#pragma once

#include <algorithm>
#include <array>
#include <optional>
#include <span>

#include "sor/types.hpp"

namespace sor {

// The part of the parent order sent to one venue.
struct Child {
    Qty qty = 0;
    Price limit = 0;  // worst price the child needs to accept
};

struct Plan {
    std::array<Child, kMaxVenues> children{};  // indexed by venue
    Qty filled = 0;
    Qty unfilled = 0;
    std::int64_t notional = 0;  // sum of price * qty
    std::int64_t fees_ppm = 0;  // sum of price * qty * fee_ppm

    // Cash paid (buy) or received (sell), including taker fees.
    double all_in(Side side) const {
        const double fees = static_cast<double>(fees_ppm) / 1e6;
        return static_cast<double>(notional) + (side == Side::Buy ? fees : -fees);
    }
};

// Splits an order across venues to get the best total price after fees.
//
// It always takes the cheapest remaining level anywhere. That is optimal when
// fees are proportional, because each venue's levels are already sorted. No heap
// allocation. Venues beyond kMaxVenues are ignored.
inline Plan route(std::span<const Venue> venues, Side side, Qty qty,
                  std::optional<Price> limit = std::nullopt) {
    const bool buy = side == Side::Buy;
    const std::size_t count = std::min(venues.size(), kMaxVenues);
    std::array<std::size_t, kMaxVenues> next{};  // next unused level per venue

    Plan plan;
    Qty left = std::max<Qty>(qty, 0);
    while (left > 0) {
        std::size_t best = count;
        std::int64_t best_key = 0;
        for (std::size_t v = 0; v < count; ++v) {
            const Venue& venue = venues[v];
            const Ladder& ladder = buy ? venue.asks : venue.bids;
            if (!venue.enabled || next[v] >= ladder.size) continue;
            const Price price = ladder.levels[next[v]].price;
            if (limit && (buy ? price > *limit : price < *limit)) continue;
            // Fee-adjusted price, scaled by 1e6 to stay in integers. Lower is better.
            const std::int64_t key = buy ? price * (1'000'000 + venue.taker_fee_ppm)
                                         : -price * (1'000'000 - venue.taker_fee_ppm);
            if (best == count || key < best_key) {
                best = v;
                best_key = key;
            }
        }
        if (best == count) break;

        const Venue& venue = venues[best];
        const Level level = (buy ? venue.asks : venue.bids).levels[next[best]++];
        const Qty take = std::min(left, level.qty);
        if (take <= 0) continue;
        plan.children[best].qty += take;
        plan.children[best].limit = level.price;
        plan.notional += level.price * take;
        plan.fees_ppm += level.price * take * venue.taker_fee_ppm;
        plan.filled += take;
        left -= take;
    }
    plan.unfilled = left;
    return plan;
}

}  // namespace sor
