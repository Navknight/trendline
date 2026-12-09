# Trendline

A trading-discipline guard and algo engine for an Indian index-options trader (Nifty / BankNifty), written in C++20. Windows is the target platform; Linux is supported for development and CI.

## Why

The trader is profitable but gives back small gains by getting greedy. The problem is behavioural, not latency. Trendline sits between the trader and the broker so every order, manual or algorithmic, passes through one **Risk Gate** that enforces the trader's own rules at the moment of temptation.

Current discipline rules (all in `engine/include/trendline/risk_gate.hpp`):

- **Profit lock.** Once day P&L peak reaches a trigger (default 8,000), a floor ratchets up at `peak * (1 - 30%)`. Falling to the floor starts a cooldown.
- **Max daily loss.** Reaching it starts a cooldown.
- **Cooldown with friction override.** New entries are blocked for a timed period (default 10 min). To override, the trader must give a reason and then wait (default 2 min). Overrides are counted and logged.
- **Overtrading limits.** Max trades per day, and a wait after a losing trade before re-entry.
- **Exits are never blocked.** Orders that reduce a position always pass.
- **Limit orders only** (market orders are rejected), in line with retail-algo rules.

## Architecture

```
 manual orders --+
                 +--> OrderPipeline --> RiskGate --> IBroker --+--> PaperBroker (works today)
 strategies -----+          |              ^                   '--> Stocko/InCred adapter (planned)
                            v              |
                        IEventLog      PnlTracker (mark-to-market, feeds RiskGate)
                  (in-memory / JSONL)
```

Implemented: order pipeline, Risk Gate, paper broker, P&L tracker, event log (in-memory and JSONL file), demo. Planned or in progress under `modules/`: `stocko` (broker adapter), `backtest`, `server` (local REST/WebSocket API for a browser UI). See `docs/ARCHITECTURE.md` and `docs/ROADMAP.md`.

## Build, run, test

CMake targets: `trendline_demo` (exists), `trendline_app` and `trendline_backtest_cli` (planned; they appear once the optional modules land). Tests are GoogleTest executables run through `ctest`.

### Linux

Needs a C++20 compiler, CMake 3.25+, Ninja, GoogleTest (and, for upcoming modules, Boost, OpenSSL, SQLite3 dev packages).

```
cmake --preset linux-release
cmake --build --preset linux-release
ctest --preset linux-release
./build/linux-release/trendline_demo
# or: scripts/run_demo.sh
```

Use `linux-debug` for a debug build.

### Windows (MSVC + vcpkg)

Install Visual Studio 2022 (C++ workload), CMake, and [vcpkg](https://github.com/microsoft/vcpkg). Set `VCPKG_ROOT` to the vcpkg folder. Dependencies (boost-asio, boost-beast, openssl, sqlite3, gtest) come from `vcpkg.json` and install automatically on configure.

```
cmake --preset windows-msvc
cmake --build --preset windows-msvc-release
ctest --preset windows-msvc-release
.\scripts\run_demo.ps1
```

## Safety and compliance

- **Not financial advice.** This software is a personal discipline tool. Trading derivatives can lose more than you expect. No warranty.
- **Paper-trade first.** Run with `PaperBroker` and in observe-only mode before any live order. Test against the broker's UAT environment.
- **SEBI / NSE retail algo rules.** Retail API trading is subject to rules including static-IP whitelisting for order APIs, daily login with 2FA, order-rate limits, limit orders only, and algo-ID tagging. Exact applicability and dates (including the NSE circular effective Nov 2026) must be confirmed with the broker. This project does not guarantee compliance.
- **Static IP.** Orders from an unregistered IP are rejected (HTTP 403). The engine must run from the registered address.
- **Daily login.** Broker tokens expire at 03:00 IST every day; the user must log in again each morning.
- **Manual orders must go through Trendline** for the guard to block them. Orders placed in the broker's own app bypass it.

## Highlights

- C++20 order pipeline where manual and algorithmic orders share one risk-checked path, with injected time for fully deterministic tests.
- Explicit risk state machine (profit lock, cooldown, friction override) covered by unit and end-to-end GoogleTest suites.
- Broker abstraction (`IBroker`) with a paper broker; real-broker adapter built from the documented Stocko/InCred API (OAuth2, binary WebSocket feed).
- Audit trail: every decision and override is logged (JSONL).
- Cross-platform CI: GCC and Clang on Linux, MSVC + vcpkg on Windows, plus ASan/UBSan job.

## Docs

- `docs/ARCHITECTURE.md` - design and failure modes
- `docs/USER_GUIDE.md` - for the trader (non-programmer)
- `docs/ROADMAP.md` - phases and open questions
- `docs/stocko/` - broker API notes
