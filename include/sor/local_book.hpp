#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string_view>

#include "sor/types.hpp"

namespace sor {

inline constexpr int kPriceDecimals = 2;  // 1 price tick = 0.01
inline constexpr int kQtyDecimals = 6;    // 1 lot = 0.000001

// Parses a non-negative decimal string into a fixed-point integer, truncating
// extra decimals. No floating point, so prices stay exact.
inline std::optional<std::int64_t> parse_fixed(std::string_view text, int decimals) {
    std::int64_t value = 0;
    int after_point = -1;  // -1: no decimal point seen yet
    bool digits = false;
    for (const char c : text) {
        if (c == '.' && after_point < 0) {
            after_point = 0;
        } else if (c >= '0' && c <= '9') {
            digits = true;
            if (after_point == decimals) continue;
            if (value > (INT64_MAX - 9) / 10) return std::nullopt;
            value = value * 10 + (c - '0');
            if (after_point >= 0) ++after_point;
        } else {
            return std::nullopt;
        }
    }
    if (!digits) return std::nullopt;
    for (int i = after_point < 0 ? 0 : after_point; i < decimals; ++i) {
        if (value > INT64_MAX / 10) return std::nullopt;
        value *= 10;
    }
    return value;
}

// A venue's order book rebuilt from snapshots and incremental updates.
struct LocalBook {
    std::map<Price, Qty, std::greater<>> bids;
    std::map<Price, Qty> asks;

    void clear() {
        bids.clear();
        asks.clear();
    }

    // qty 0 removes the level.
    void set(Side side, Price price, Qty qty) {
        if (side == Side::Buy) {
            update(bids, price, qty);
        } else {
            update(asks, price, qty);
        }
    }

    // Drops levels beyond the subscribed depth.
    void truncate(std::size_t depth) {
        while (bids.size() > depth) bids.erase(std::prev(bids.end()));
        while (asks.size() > depth) asks.erase(std::prev(asks.end()));
    }

    // Copies the best kDepth levels of each side into the router's view.
    void copy_to(Venue& venue) const {
        venue.bids = {};
        venue.asks = {};
        for (const auto& [price, qty] : bids)
            if (!venue.bids.add(price, qty)) break;
        for (const auto& [price, qty] : asks)
            if (!venue.asks.add(price, qty)) break;
    }

private:
    template <class Map>
    static void update(Map& map, Price price, Qty qty) {
        if (qty == 0) {
            map.erase(price);
        } else {
            map[price] = qty;
        }
    }
};

}  // namespace sor
