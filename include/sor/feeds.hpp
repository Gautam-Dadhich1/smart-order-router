#pragma once

#include <cstdint>
#include <string_view>

#include "sor/local_book.hpp"

namespace sor {

enum class Exchange : std::uint8_t { Binance, Okx, Bybit, Coinbase, Kraken };

// Sequence state needed to detect lost updates (OKX only).
struct FeedState {
    LocalBook book;
    std::int64_t sequence = -1;
    bool ready = false;  // a snapshot has been applied

    void reset() {
        book.clear();
        sequence = -1;
        ready = false;
    }
};

// Applies one WebSocket message. Messages that carry no book data are ignored.
// Returns false if the book can no longer be trusted and the feed must
// reconnect: malformed data, a server error or a sequence gap.
bool apply_message(Exchange exchange, std::string_view text, FeedState& state);

}  // namespace sor
