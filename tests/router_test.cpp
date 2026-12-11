#include <gtest/gtest.h>

#include <limits>
#include <random>
#include <vector>

#include "sor/router.hpp"

namespace {

using sor::Side;
using sor::Venue;

Venue venue(std::int64_t fee_ppm, std::vector<sor::Level> bids, std::vector<sor::Level> asks) {
    Venue v;
    v.taker_fee_ppm = fee_ppm;
    v.enabled = true;
    for (const auto& l : bids) v.bids.add(l.price, l.qty);
    for (const auto& l : asks) v.asks.add(l.price, l.qty);
    return v;
}

TEST(Router, SplitsAcrossVenuesByPrice) {
    const std::vector<Venue> venues{venue(0, {}, {{100, 5}, {103, 5}}),
                                    venue(0, {}, {{101, 5}, {102, 5}})};
    const auto plan = sor::route(venues, Side::Buy, 12);
    EXPECT_EQ(plan.children[0].qty, 5);
    EXPECT_EQ(plan.children[1].qty, 7);
    EXPECT_EQ(plan.children[1].limit, 102);
    EXPECT_EQ(plan.notional, 100 * 5 + 101 * 5 + 102 * 2);
    EXPECT_EQ(plan.unfilled, 0);
}

TEST(Router, FeesCanOutweighABetterQuotedPrice) {
    const std::vector<Venue> venues{venue(2000, {}, {{10'000, 5}}),   // 10020 after fee
                                    venue(100, {}, {{10'010, 5}})};  // 10011 after fee
    EXPECT_EQ(sor::route(venues, Side::Buy, 5).children[1].qty, 5);
}

TEST(Router, SellTakesHighestBidAfterFees) {
    const std::vector<Venue> venues{venue(2000, {{10'010, 5}}, {}),  // 9990 after fee
                                    venue(0, {{10'000, 5}}, {})};
    const auto plan = sor::route(venues, Side::Sell, 8);
    EXPECT_EQ(plan.children[1].qty, 5);
    EXPECT_EQ(plan.children[0].qty, 3);
    EXPECT_DOUBLE_EQ(plan.all_in(Side::Sell), 50'000 + 30'030 - 60.06);
}

TEST(Router, RespectsLimitAndReportsUnfilled) {
    const std::vector<Venue> venues{venue(0, {}, {{100, 5}, {105, 5}})};
    const auto plan = sor::route(venues, Side::Buy, 8, 100);
    EXPECT_EQ(plan.filled, 5);
    EXPECT_EQ(plan.unfilled, 3);
}

TEST(Router, SkipsDisabledVenues) {
    std::vector<Venue> venues{venue(0, {}, {{90, 5}}), venue(0, {}, {{100, 5}})};
    venues[0].enabled = false;
    const auto plan = sor::route(venues, Side::Buy, 5);
    EXPECT_EQ(plan.children[0].qty, 0);
    EXPECT_EQ(plan.children[1].qty, 5);
}

TEST(Router, HandlesNoLiquidityAndNonPositiveQty) {
    EXPECT_EQ(sor::route({}, Side::Buy, 5).unfilled, 5);
    const std::vector<Venue> venues{venue(0, {}, {{100, 5}})};
    EXPECT_EQ(sor::route(venues, Side::Buy, -1).filled, 0);
}

// Compares the greedy plan with every possible split on small random books.
TEST(Router, MatchesBruteForceOnRandomBooks) {
    std::mt19937 rng(11);
    const auto pick = [&](int lo, int hi) {
        return std::uniform_int_distribution<int>(lo, hi)(rng);
    };
    for (int round = 0; round < 500; ++round) {
        const Side side = round % 2 ? Side::Buy : Side::Sell;
        const bool buy = side == Side::Buy;
        std::vector<Venue> venues;
        for (int v = 0; v < 3; ++v) {
            std::vector<sor::Level> ladder;
            sor::Price price = 1000 + pick(-5, 5);
            for (int l = 0; l < 3; ++l) {
                ladder.push_back({price, pick(1, 4)});
                price += buy ? pick(1, 4) : -pick(1, 4);
            }
            venues.push_back(venue(pick(0, 5) * 1000, ladder, ladder));
        }
        const sor::Qty qty = pick(1, 12);

        // Cost of taking q from one venue alone, or infinity if it lacks depth.
        const auto cost = [&](std::size_t v, sor::Qty q) {
            const auto plan = sor::route(std::span(&venues[v], 1), side, q);
            if (plan.unfilled > 0) return std::numeric_limits<double>::infinity();
            return buy ? plan.all_in(side) : -plan.all_in(side);
        };
        double best = std::numeric_limits<double>::infinity();
        for (sor::Qty a = 0; a <= qty; ++a)
            for (sor::Qty b = 0; a + b <= qty; ++b)
                best = std::min(best, cost(0, a) + cost(1, b) + cost(2, qty - a - b));

        const auto plan = sor::route(venues, side, qty);
        if (best == std::numeric_limits<double>::infinity()) {
            EXPECT_GT(plan.unfilled, 0);
        } else {
            ASSERT_NEAR(buy ? plan.all_in(side) : -plan.all_in(side), best, 1e-6)
                << "round " << round;
        }
    }
}

}  // namespace
