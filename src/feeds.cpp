#include "sor/feeds.hpp"

#include <boost/json.hpp>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <string>

namespace sor {
namespace {

namespace json = boost::json;

std::int64_t fixed(const json::value& value, int decimals) {
    const auto parsed = parse_fixed(value.as_string(), decimals);
    if (!parsed) throw std::runtime_error("bad number");
    return *parsed;
}

// [["price", "qty", ...], ...]
void apply_pairs(const json::value& levels, Side side, LocalBook& book) {
    for (const auto& level : levels.as_array()) {
        const auto& pair = level.as_array();
        book.set(side, fixed(pair.at(0), kPriceDecimals), fixed(pair.at(1), kQtyDecimals));
    }
}

// Full snapshot every message: {"lastUpdateId":1,"bids":[...],"asks":[...]}
void binance(const json::object& message, FeedState& state) {
    if (!message.contains("lastUpdateId")) return;
    state.book.clear();
    apply_pairs(message.at("bids"), Side::Buy, state.book);
    apply_pairs(message.at("asks"), Side::Sell, state.book);
    state.ready = true;
}

bool okx(const json::object& message, FeedState& state) {
    if (const auto* event = message.if_contains("event")) return event->as_string() != "error";
    const auto* data = message.if_contains("data");
    if (!data) return true;
    const bool snapshot = message.at("action").as_string() == "snapshot";
    for (const auto& item : data->as_array()) {
        const auto& update = item.as_object();
        if (snapshot) {
            state.book.clear();
            state.ready = true;
        } else if (!state.ready || update.at("prevSeqId").to_number<std::int64_t>() !=
                                       state.sequence) {
            return false;
        }
        state.sequence = update.at("seqId").to_number<std::int64_t>();
        apply_pairs(update.at("bids"), Side::Buy, state.book);
        apply_pairs(update.at("asks"), Side::Sell, state.book);
    }
    return true;
}

bool bybit(const json::object& message, FeedState& state) {
    if (const auto* success = message.if_contains("success")) return success->as_bool();
    const auto* type = message.if_contains("type");
    if (!type) return true;
    if (type->as_string() == "snapshot") {
        state.book.clear();
        state.ready = true;
    } else if (!state.ready) {
        return false;
    }
    const auto& data = message.at("data").as_object();
    apply_pairs(data.at("b"), Side::Buy, state.book);
    apply_pairs(data.at("a"), Side::Sell, state.book);
    return true;
}

bool coinbase(const json::object& message, FeedState& state) {
    const auto& type = message.at("type").as_string();
    if (type == "error") return false;
    if (type == "snapshot") {
        state.book.clear();
        apply_pairs(message.at("bids"), Side::Buy, state.book);
        apply_pairs(message.at("asks"), Side::Sell, state.book);
        state.ready = true;
    } else if (type == "l2update") {
        if (!state.ready) return false;
        for (const auto& change : message.at("changes").as_array()) {
            const auto& c = change.as_array();
            state.book.set(c.at(0).as_string() == "buy" ? Side::Buy : Side::Sell,
                           fixed(c.at(1), kPriceDecimals), fixed(c.at(2), kQtyDecimals));
        }
    }
    return true;
}

// Kraken sends JSON numbers rather than strings.
std::int64_t rounded(const json::value& value, int decimals) {
    return std::llround(value.to_number<double>() * std::pow(10.0, decimals));
}

constexpr std::size_t kKrakenDepth = 25;

bool kraken(const json::object& message, FeedState& state) {
    if (const auto* success = message.if_contains("success")) return success->as_bool();
    const auto* channel = message.if_contains("channel");
    if (!channel || channel->as_string() != "book") return true;
    if (message.at("type").as_string() == "snapshot") {
        state.book.clear();
        state.ready = true;
    } else if (!state.ready) {
        return false;
    }
    for (const auto& item : message.at("data").as_array()) {
        const auto apply = [&](const char* key, Side side) {
            for (const auto& level : item.at(key).as_array()) {
                state.book.set(side, rounded(level.at("price"), kPriceDecimals),
                               rounded(level.at("qty"), kQtyDecimals));
            }
        };
        apply("bids", Side::Buy);
        apply("asks", Side::Sell);
    }
    // Kraken stops updating levels that fall out of the subscribed depth.
    state.book.truncate(kKrakenDepth);
    return true;
}

}  // namespace

bool apply_message(Exchange exchange, std::string_view text, FeedState& state) {
    try {
        const json::value parsed = json::parse(text);
        const auto& message = parsed.as_object();
        switch (exchange) {
            case Exchange::Binance:
                binance(message, state);
                return true;
            case Exchange::Okx:
                return okx(message, state);
            case Exchange::Bybit:
                return bybit(message, state);
            case Exchange::Coinbase:
                return coinbase(message, state);
            case Exchange::Kraken:
                return kraken(message, state);
        }
        return false;
    } catch (const std::exception&) {
        return false;
    }
}

}  // namespace sor
