# Smart Order Router

Splits an order across several venues to get the best total price after taker
fees. C++20, header-only, no heap allocation on the routing path.

**Status:** routing core plus live public order books from Binance, OKX, Bybit,
Coinbase and Kraken over WebSocket. It reads market data only and sends no
orders. FIX and gRPC connectivity are not built.

## How it works

At each step the router takes the cheapest fee-adjusted level across all enabled
venues, until the order is filled or the limit price is reached. With
proportional fees this is optimal; a test checks it against every possible split
on small random books.

## Build and test

Needs CMake 3.20+, a C++20 compiler, GoogleTest, Boost 1.81+ and OpenSSL.

```bash
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/sor_bench
./build/sor_live 300 10   # seconds, assumed taker fee in bps
```

## Benchmark

Apple M1, Release build, 200k random orders over 5 venues with 20 levels each.

| Measure | Result |
| --- | --- |
| Route decision p50 / p99 | 125 ns / about 300 ns |
| Slippage vs sending to the best single venue | 0.4% lower |
| Slippage vs sending to the best top quote | 41% lower |

Latency is the decision only, with books already in memory. The slippage
figures come from a random book generator and say nothing about real markets.

## Live books

BTC/USDT, one 300 s run on 11 Dec 2026, sampled every second, buys and sells,
with an assumed 10 bps taker fee on every venue. Average cost against the
consolidated mid, in bps, fees included (lower is better):

| Size (BTC) | Router | Best single venue | Best top quote |
| --- | --- | --- | --- |
| 0.01 | 9.527 | 9.532 | 9.550 |
| 0.1 | 9.561 | 9.570 | 9.623 |
| 0.5 | 9.723 | 9.785 | 9.916 |
| 1.0 | 9.853 | 9.968 | 10.140 |

This is a paper comparison against visible depth: no latency, no queue position
and no market impact. At 1 BTC about 40% of samples were left out because a
baseline venue lacked depth within the 20 levels used. One short run on one pair
is not a general result.

## Not handled yet

- Minimum order size, lot size and per-venue tick size
- Venue latency and fill probability
- Kraken book checksums; sequence gaps are checked for OKX only
- Child order lifecycle: rejects, partial fills, re-routing
