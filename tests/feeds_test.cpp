#include <gtest/gtest.h>

#include "sor/feeds.hpp"

namespace {

using sor::apply_message;
using sor::Exchange;
using sor::FeedState;

TEST(ParseFixed, IsExactAndRejectsJunk) {
    EXPECT_EQ(sor::parse_fixed("60123.45", 2), 6012345);
    EXPECT_EQ(sor::parse_fixed("60123.4", 2), 6012340);
    EXPECT_EQ(sor::parse_fixed("7", 2), 700);
    EXPECT_EQ(sor::parse_fixed("0.12345678", 6), 123456);
    EXPECT_FALSE(sor::parse_fixed("", 2));
    EXPECT_FALSE(sor::parse_fixed(".", 2));
    EXPECT_FALSE(sor::parse_fixed("1e5", 2));
    EXPECT_FALSE(sor::parse_fixed("99999999999999999999", 2));
}

TEST(Feeds, BinanceReplacesBookEachMessage) {
    FeedState state;
    EXPECT_TRUE(apply_message(Exchange::Binance,
        R"({"lastUpdateId":1,"bids":[["100.00","1"]],"asks":[["101.00","2"]]})", state));
    EXPECT_TRUE(apply_message(Exchange::Binance,
        R"({"lastUpdateId":2,"bids":[["99.00","3"]],"asks":[["102.00","4"]]})", state));
    ASSERT_EQ(state.book.bids.size(), 1u);
    EXPECT_EQ(state.book.bids.begin()->first, 9900);
    EXPECT_EQ(state.book.asks.begin()->second, 4'000'000);
}

TEST(Feeds, OkxAppliesUpdatesAndDetectsGaps) {
    FeedState state;
    EXPECT_TRUE(apply_message(Exchange::Okx,
        R"({"action":"snapshot","data":[{"bids":[["100","1","0","1"]],"asks":[["101","1","0","1"]],"prevSeqId":-1,"seqId":10}]})",
        state));
    EXPECT_TRUE(apply_message(Exchange::Okx,
        R"({"action":"update","data":[{"bids":[["100","0","0","0"]],"asks":[],"prevSeqId":10,"seqId":11}]})",
        state));
    EXPECT_TRUE(state.book.bids.empty());
    EXPECT_FALSE(apply_message(Exchange::Okx,
        R"({"action":"update","data":[{"bids":[],"asks":[],"prevSeqId":15,"seqId":16}]})", state));
}

TEST(Feeds, BybitSnapshotThenDelta) {
    FeedState state;
    EXPECT_TRUE(apply_message(Exchange::Bybit,
        R"({"type":"snapshot","data":{"b":[["100","1"]],"a":[["101","1"]]}})", state));
    EXPECT_TRUE(apply_message(Exchange::Bybit,
        R"({"type":"delta","data":{"b":[["100.5","2"]],"a":[["101","0"]]}})", state));
    EXPECT_EQ(state.book.bids.begin()->first, 10050);
    EXPECT_TRUE(state.book.asks.empty());
}

TEST(Feeds, CoinbaseSnapshotThenUpdate) {
    FeedState state;
    EXPECT_TRUE(apply_message(Exchange::Coinbase,
        R"({"type":"snapshot","bids":[["100","1"]],"asks":[["101","1"]]})", state));
    EXPECT_TRUE(apply_message(Exchange::Coinbase,
        R"({"type":"l2update","changes":[["sell","101","0.00000000"],["buy","99","2"]]})", state));
    EXPECT_TRUE(state.book.asks.empty());
    EXPECT_EQ(state.book.bids.size(), 2u);
}

TEST(Feeds, KrakenNumbersAndHeartbeats) {
    FeedState state;
    EXPECT_TRUE(apply_message(Exchange::Kraken, R"({"channel":"heartbeat"})", state));
    EXPECT_FALSE(state.ready);
    EXPECT_TRUE(apply_message(Exchange::Kraken,
        R"({"channel":"book","type":"snapshot","data":[{"bids":[{"price":100.1,"qty":0.5}],"asks":[{"price":101.2,"qty":1.0}]}]})",
        state));
    EXPECT_EQ(state.book.bids.begin()->first, 10010);
    EXPECT_EQ(state.book.bids.begin()->second, 500'000);
}

TEST(Feeds, RejectsMalformedInputAndErrors) {
    FeedState state;
    EXPECT_FALSE(apply_message(Exchange::Binance, "not json", state));
    EXPECT_FALSE(apply_message(Exchange::Okx, R"({"event":"error"})", state));
    EXPECT_FALSE(apply_message(Exchange::Bybit, R"({"success":false})", state));
    EXPECT_FALSE(apply_message(Exchange::Coinbase, R"({"type":"l2update","changes":[]})", state));
}

}  // namespace
