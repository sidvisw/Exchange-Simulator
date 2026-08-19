# Exchange Simulator

A compact C++ exchange simulator with three core components:
- Order Server: accepts client order flow over TCP.
- Matching Engine: maintains per-ticker order books and matches orders.
- Market Data Publisher: sends incremental multicast updates and periodic snapshots.

It includes a simple integration client that tests:
- New order
- Modify flow (implemented as cancel + new)
- Cancel order
- Incremental market data reception
- Snapshot market data reception

## Prerequisites

- Linux/WSL environment (recommended)
- `g++` with C++20 support
- `make`
- `pthread` support (standard on Linux)

## Project Layout

- `common/`: shared networking, queue, memory pool, logger, utilities
- `exchange/`: exchange runtime and components
- `exchange/tests/simple_client.cpp`: integration test client
- `Makefile`: build and test entrypoint

## Build

From repo root:

```bash
make clean
make -j4
```

Default build profile is `release`.

### Explicit profiles

Release (max optimization):

```bash
make BUILD=release -j4
```

Debug (no optimization):

```bash
make BUILD=debug -j4
```

You can also use convenience targets:

```bash
make release
make debug
```

## Run

Run exchange server:

```bash
make run
```

This runs the release binary by default:
- `build/release/bin/exchange_main`

## Test

Run end-to-end test (starts exchange, runs client, validates flows):

```bash
make test
```

The test binary is:
- `build/release/bin/simple_client`

## Clean

Remove build outputs and log files:

```bash
make clean
```

## Notes

- Network defaults are currently localhost/TCP + multicast addresses configured in the code.
- Snapshot publish interval can be overridden for faster validation:

```bash
SNAPSHOT_INTERVAL_SEC=1 make test
```
