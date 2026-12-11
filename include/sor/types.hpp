#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace sor {

using Price = std::int64_t;  // integer ticks, shared by all venues
using Qty = std::int64_t;    // integer lots, shared by all venues

enum class Side : std::uint8_t { Buy, Sell };

inline constexpr std::size_t kMaxVenues = 16;
inline constexpr std::size_t kDepth = 20;

struct Level {
    Price price = 0;
    Qty qty = 0;
};

// One side of a venue's book, best price first.
struct Ladder {
    std::array<Level, kDepth> levels{};
    std::size_t size = 0;

    // Levels must be added best first. Returns false when full.
    bool add(Price price, Qty qty) {
        if (size == kDepth) return false;
        levels[size++] = {price, qty};
        return true;
    }
};

struct Venue {
    Ladder bids;
    Ladder asks;
    std::int64_t taker_fee_ppm = 0;  // 1000 ppm = 10 bps
    bool enabled = false;            // false: disconnected or stale
};

}  // namespace sor
