# Smart Order Router

Splits an order across several venues to get the best total price after taker
fees. C++20, header-only, no heap allocation on the routing path.

**Status:** routing core only, running on synthetic books. Exchange
connectivity (WebSocket market data, FIX, gRPC) is not built yet.

## How it works

At each step the router takes the cheapest fee-adjusted level across all enabled
venues, until the order is filled or the limit price is reached. With
proportional fees this is optimal; a test checks it against every possible split
on small random books.

## Build and test

Needs CMake 3.20+, a C++20 compiler and GoogleTest.

```bash
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/sor_bench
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

## Not handled yet

- Minimum order size, lot size and per-venue tick size
- Venue latency and fill probability
- Child order lifecycle: rejects, partial fills, re-routing
