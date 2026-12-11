// Connects to five public BTC/USDT order book feeds and, once a second, compares
// the router with single-venue execution on the books as they are right then.
// Read-only market data: no API keys and no orders are sent.
//
// Usage: sor_live [seconds] [taker_fee_bps]
#include <algorithm>
#include <array>
#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/beast/websocket/ssl.hpp>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <vector>

#include "sor/feeds.hpp"
#include "sor/router.hpp"

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace ssl = asio::ssl;
namespace websocket = beast::websocket;
using asio::ip::tcp;
using Clock = std::chrono::steady_clock;
using sor::Side;

constexpr auto kStaleAfter = std::chrono::seconds(10);

struct Feed {
    sor::Exchange exchange;
    const char* name;
    const char* host;
    const char* port;
    const char* path;
    const char* subscribe;  // empty: the path already selects the stream
    sor::FeedState state{};
    Clock::time_point last_message{};

    bool fresh() const { return state.ready && Clock::now() - last_message < kStaleAfter; }
};

asio::awaitable<void> stream(Feed& feed, ssl::context& tls) {
    const auto executor = co_await asio::this_coro::executor;
    tcp::resolver resolver(executor);
    websocket::stream<beast::ssl_stream<beast::tcp_stream>> ws(executor, tls);

    const auto addresses = co_await resolver.async_resolve(feed.host, feed.port, asio::use_awaitable);
    beast::get_lowest_layer(ws).expires_after(std::chrono::seconds(10));
    co_await beast::get_lowest_layer(ws).async_connect(addresses, asio::use_awaitable);

    if (!SSL_set_tlsext_host_name(ws.next_layer().native_handle(), feed.host))
        throw std::runtime_error("cannot set TLS server name");
    ws.next_layer().set_verify_callback(ssl::host_name_verification(feed.host));
    co_await ws.next_layer().async_handshake(ssl::stream_base::client, asio::use_awaitable);

    beast::get_lowest_layer(ws).expires_never();
    ws.set_option(websocket::stream_base::timeout::suggested(beast::role_type::client));
    ws.read_message_max(64 * 1024 * 1024);  // Coinbase's snapshot is large
    co_await ws.async_handshake(std::string(feed.host) + ":" + feed.port, feed.path,
                                asio::use_awaitable);
    if (*feed.subscribe) {
        co_await ws.async_write(asio::buffer(std::string_view(feed.subscribe)), asio::use_awaitable);
    }

    beast::flat_buffer buffer;
    for (;;) {
        co_await ws.async_read(buffer, asio::use_awaitable);
        const auto data = buffer.data();
        const std::string_view text(static_cast<const char*>(data.data()), data.size());
        if (!sor::apply_message(feed.exchange, text, feed.state))
            throw std::runtime_error("bad message: " + std::string(text.substr(0, 200)));
        feed.last_message = Clock::now();
        buffer.consume(buffer.size());
    }
}

// Reconnects forever, with a fixed pause between attempts.
asio::awaitable<void> run_feed(Feed& feed, ssl::context& tls) {
    asio::steady_timer pause(co_await asio::this_coro::executor);
    for (;;) {
        try {
            co_await stream(feed, tls);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "%s: %s; reconnecting\n", feed.name, error.what());
        }
        feed.state.reset();
        pause.expires_after(std::chrono::seconds(2));
        co_await pause.async_wait(asio::use_awaitable);
    }
}

constexpr std::array<double, 4> kSizesBtc{0.01, 0.1, 0.5, 1.0};

struct Totals {
    int samples = 0;
    int skipped = 0;  // not enough visible depth
    double routed = 0, best_single = 0, top_quote = 0;  // summed cost in bps
};

void sample(const std::vector<Feed>& feeds, std::int64_t fee_ppm,
            std::array<Totals, kSizesBtc.size()>& totals) {
    std::vector<sor::Venue> venues(feeds.size());
    sor::Price bid = 0, ask = 0;
    int live = 0;
    for (std::size_t i = 0; i < feeds.size(); ++i) {
        auto& venue = venues[i];
        if (!feeds[i].fresh()) continue;
        feeds[i].state.book.copy_to(venue);
        if (venue.bids.size == 0 || venue.asks.size == 0) continue;
        venue.enabled = true;
        venue.taker_fee_ppm = fee_ppm;
        bid = std::max(bid, venue.bids.levels[0].price);
        ask = ask == 0 ? venue.asks.levels[0].price : std::min(ask, venue.asks.levels[0].price);
        ++live;
    }
    if (live < 2) return;
    // Consolidated mid. Venues can be crossed with each other; that is fine here.
    const double mid = static_cast<double>(bid + ask) / 2;

    for (std::size_t s = 0; s < kSizesBtc.size(); ++s) {
        const auto qty = static_cast<sor::Qty>(kSizesBtc[s] * 1e6);
        for (const Side side : {Side::Buy, Side::Sell}) {
            const bool buy = side == Side::Buy;
            const auto cost_bps = [&](const sor::Plan& plan) {
                const double at_mid = mid * static_cast<double>(qty);
                const double diff = plan.all_in(side) - at_mid;
                return (buy ? diff : -diff) / at_mid * 1e4;
            };

            const auto routed = sor::route(venues, side, qty);
            bool found = false;
            double best_single = 0;
            std::size_t top = venues.size();
            for (std::size_t v = 0; v < venues.size(); ++v) {
                if (!venues[v].enabled) continue;
                const auto single = sor::route(std::span(&venues[v], 1), side, qty);
                if (single.unfilled == 0 && (!found || cost_bps(single) < best_single)) {
                    best_single = cost_bps(single);
                    found = true;
                }
                if (top == venues.size() ||
                    (buy ? venues[v].asks.levels[0].price < venues[top].asks.levels[0].price
                         : venues[v].bids.levels[0].price > venues[top].bids.levels[0].price))
                    top = v;
            }
            const auto top_plan = sor::route(std::span(&venues[top], 1), side, qty);
            auto& total = totals[s];
            if (!found || routed.unfilled > 0 || top_plan.unfilled > 0) {
                ++total.skipped;
                continue;
            }
            ++total.samples;
            total.routed += cost_bps(routed);
            total.best_single += best_single;
            total.top_quote += cost_bps(top_plan);
        }
    }
}

asio::awaitable<void> measure(asio::io_context& io, const std::vector<Feed>& feeds, int seconds,
                              std::int64_t fee_ppm) {
    asio::steady_timer timer(co_await asio::this_coro::executor);
    std::array<Totals, kSizesBtc.size()> totals{};
    for (int second = 1; second <= seconds; ++second) {
        timer.expires_after(std::chrono::seconds(1));
        co_await timer.async_wait(asio::use_awaitable);
        sample(feeds, fee_ppm, totals);
        if (second % 10 == 0 || second == seconds) {
            std::printf("t=%ds live:", second);
            for (const auto& feed : feeds)
                if (feed.fresh()) std::printf(" %s", feed.name);
            std::printf("\n");
            std::fflush(stdout);
        }
    }

    std::printf("\nAverage cost vs consolidated mid, bps, fees included (%.1f bps each)\n",
                static_cast<double>(fee_ppm) / 100);
    std::printf("%8s %8s %8s %8s %12s %12s\n", "BTC", "samples", "skipped", "routed",
                "best venue", "top quote");
    for (std::size_t s = 0; s < totals.size(); ++s) {
        const auto& t = totals[s];
        const double n = std::max(t.samples, 1);
        std::printf("%8.2f %8d %8d %8.3f %12.3f %12.3f\n", kSizesBtc[s], t.samples, t.skipped,
                    t.routed / n, t.best_single / n, t.top_quote / n);
    }
    io.stop();
}

}  // namespace

int main(int argc, char** argv) {
    const int seconds = argc > 1 ? std::atoi(argv[1]) : 60;
    const double fee_bps = argc > 2 ? std::atof(argv[2]) : 10.0;
    if (seconds <= 0 || fee_bps < 0) {
        std::fprintf(stderr, "usage: sor_live [seconds] [taker_fee_bps]\n");
        return 2;
    }

    std::vector<Feed> feeds{
        {sor::Exchange::Binance, "binance", "data-stream.binance.vision", "443",
         "/ws/btcusdt@depth20@100ms", ""},
        {sor::Exchange::Okx, "okx", "ws.okx.com", "8443", "/ws/v5/public",
         R"({"op":"subscribe","args":[{"channel":"books","instId":"BTC-USDT"}]})"},
        {sor::Exchange::Bybit, "bybit", "stream.bybit.com", "443", "/v5/public/spot",
         R"({"op":"subscribe","args":["orderbook.50.BTCUSDT"]})"},
        {sor::Exchange::Coinbase, "coinbase", "ws-feed.exchange.coinbase.com", "443", "/",
         R"({"type":"subscribe","product_ids":["BTC-USDT"],"channels":["level2_batch","heartbeat"]})"},
        {sor::Exchange::Kraken, "kraken", "ws.kraken.com", "443", "/v2",
         R"({"method":"subscribe","params":{"channel":"book","symbol":["BTC/USDT"],"depth":25}})"},
    };

    ssl::context tls(ssl::context::tls_client);
    tls.set_default_verify_paths();
    tls.set_verify_mode(ssl::verify_peer);

    asio::io_context io;  // single thread, so feeds and sampling need no locks
    for (auto& feed : feeds) asio::co_spawn(io, run_feed(feed, tls), asio::detached);
    asio::co_spawn(io, measure(io, feeds, seconds, static_cast<std::int64_t>(fee_bps * 100)),
                   asio::detached);
    io.run();
}
