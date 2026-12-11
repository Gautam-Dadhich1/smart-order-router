// Routes random buy and sell orders over five synthetic venue books and reports
// decision latency and the cost saved against two single-venue baselines.
// The savings depend entirely on the generator below. They are not market data.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>
#include <vector>

#include "sor/router.hpp"

namespace {

using Clock = std::chrono::steady_clock;
using sor::Side;

constexpr int kOrders = 200'000;
constexpr int kVenues = 5;
constexpr sor::Price kMid = 6'000'000;  // e.g. 60000.00 with a 0.01 tick

}  // namespace

int main() {
    std::mt19937_64 rng(42);
    const auto pick = [&](std::int64_t lo, std::int64_t hi) {
        return std::uniform_int_distribution<std::int64_t>(lo, hi)(rng);
    };

    std::vector<long long> ns;
    ns.reserve(kOrders);
    double routed_cost = 0, best_venue_cost = 0, top_quote_cost = 0;  // slippage vs mid
    int compared = 0;

    for (int i = 0; i < kOrders; ++i) {
        std::vector<sor::Venue> venues(kVenues);
        for (int v = 0; v < kVenues; ++v) {
            auto& venue = venues[static_cast<std::size_t>(v)];
            venue.enabled = true;
            venue.taker_fee_ppm = 200 + 100 * v;  // 2 to 6 bps
            sor::Price ask = kMid + pick(1, 300);
            sor::Price bid = kMid - pick(1, 300);
            for (std::size_t l = 0; l < sor::kDepth; ++l) {
                venue.asks.add(ask, pick(1, 200));
                venue.bids.add(bid, pick(1, 200));
                ask += pick(1, 100);
                bid -= pick(1, 100);
            }
        }
        const Side side = pick(0, 1) ? Side::Buy : Side::Sell;
        const sor::Qty qty = pick(100, 1500);

        const auto start = Clock::now();
        const auto plan = sor::route(venues, side, qty);
        ns.push_back(std::chrono::nanoseconds(Clock::now() - start).count());

        // Slippage: how much worse than the mid price, fees included.
        const double at_mid = static_cast<double>(kMid * qty);
        const auto slippage = [&](const sor::Plan& p) {
            return side == Side::Buy ? p.all_in(side) - at_mid : at_mid - p.all_in(side);
        };

        // Baseline 1: the whole order on whichever single venue is cheapest in total.
        // Baseline 2: the whole order on the venue showing the best top quote.
        double best_single = 0;
        bool found = false;
        std::size_t top = 0;
        for (std::size_t v = 0; v < venues.size(); ++v) {
            const auto single = sor::route(std::span(&venues[v], 1), side, qty);
            if (single.unfilled == 0 && (!found || slippage(single) < best_single)) {
                best_single = slippage(single);
                found = true;
            }
            if (side == Side::Buy
                    ? venues[v].asks.levels[0].price < venues[top].asks.levels[0].price
                    : venues[v].bids.levels[0].price > venues[top].bids.levels[0].price)
                top = v;
        }
        const auto top_plan = sor::route(std::span(&venues[top], 1), side, qty);
        if (!found || plan.unfilled > 0 || top_plan.unfilled > 0) continue;
        routed_cost += slippage(plan);
        best_venue_cost += best_single;
        top_quote_cost += slippage(top_plan);
        ++compared;
    }

    std::sort(ns.begin(), ns.end());
    const auto at = [&](double q) {
        return ns[static_cast<std::size_t>(q * static_cast<double>(ns.size() - 1))];
    };
    std::printf("decision latency: p50 %lld ns, p99 %lld ns, p99.9 %lld ns, max %lld ns\n",
                at(0.50), at(0.99), at(0.999), ns.back());
    std::printf("slippage reduction over %d comparable orders:\n", compared);
    std::printf("  vs best single venue : %.1f%%\n", 100 * (1 - routed_cost / best_venue_cost));
    std::printf("  vs best top quote    : %.1f%%\n", 100 * (1 - routed_cost / top_quote_cost));
}
