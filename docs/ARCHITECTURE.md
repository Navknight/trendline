# Architecture

Status legend: **[done]** exists in `engine/`, **[planned]** under `modules/` or not started.

## Components

| Component | Role | Status |
|---|---|---|
| `OrderPipeline` | intent -> validation -> `RiskGate::check` -> `IBroker`; logs every decision | done |
| `RiskGate` | Discipline rules and state machine | done |
| `IBroker` / `PaperBroker` | Broker interface; simulated fills with costs | done |
| `PnlTracker` | Marks positions to market, feeds day P&L to the gate | done |
| `IEventLog` (in-memory, JSONL) | Audit trail | done (SQLite sink planned) |
| Stocko/InCred adapter (`modules/stocko`) | REST orders + WebSocket feed | planned |
| Backtester (`modules/backtest`) | Replays ticks through the same gate | planned |
| Local server (`modules/server`) | REST/WebSocket API for a browser UI | planned |
| Strategy runner | `on_tick/on_bar/on_fill` plugins emitting intents | planned |

## Data flow

```
ticks -> broker.feed_tick -> PnlTracker -> RiskGate.on_pnl(day_pnl)
intent -> OrderPipeline.submit -> RiskGate.check -> IBroker.place -> fill -> PnlTracker -> RiskGate.on_trade_closed
                       every step -> IEventLog
```

Time is passed in by the caller (unix seconds), never read from a clock inside the engine, so tests and backtests are deterministic.

The pipeline derives `reduces_position` from broker positions and ignores the caller's flag, so an entry cannot be disguised as an exit. Market orders are rejected.

## Threading model

Current code is single-threaded and synchronous. Planned: a market-data thread and a strategy thread connected by a lock-free queue, one engine thread owning the pipeline/gate (so the gate needs no locks), and the local server on its own thread submitting commands to the engine via a queue.

## Order lifecycle

1. Intent created (UI button or strategy).
2. Pipeline validates (limit only, lot-size multiple, positive qty).
3. Pipeline computes whether it reduces an open position.
4. `RiskGate::check` returns allowed or a human-readable reason.
5. If allowed, broker places it; broker may still reject (reported as `broker_error`).
6. Fill updates positions and P&L; closed trades update the gate.
7. Decision, order id and outcome are appended to the event log.

## RiskGate state machine

```
        +--------+  peak>=trigger and pnl<=floor, or pnl<=-max_loss   +---------+
        | NORMAL | --------------------------------------------------> | LOCKED  |
        +--------+ <-- cooldown expires                                +---------+
             ^                                                           |
             |                                           request_override(reason)
             |                                                           v
             |      wait elapsed and next entry attempt           +---------------+
             +---------------------------------------------------- | OVERRIDE_WAIT |
               (override counted, peak reset to current P&L)       +---------------+
```

- Floor is `-max_daily_loss` until peak reaches `profit_lock_trigger`, then `peak * (1 - max_giveback_fraction)`.
- While locked, entries get the lock reason; exits always pass.
- An override needs a non-empty reason and a wait (`override_wait_seconds`). After the wait, the next entry attempt consumes the override, clears the lock, and resets the peak to current P&L so it does not re-lock immediately.
- Independent of lock: max trades per day, and re-entry wait after a losing trade.

## Failure modes (target behaviour for the live broker adapter)

| Failure | Handling |
|---|---|
| Token expires 03:00 IST (no refresh) | Treat as logged out; stop sending orders; prompt for new login in the morning. Never retry with the old token. |
| Static IP mismatch (HTTP 403, error 40300) | Surface a clear message; do not retry in a loop; no orders are possible from this machine. |
| WebSocket drop | Reconnect, resubscribe, send heartbeats every 8-10 s; mark P&L stale until fresh ticks arrive. |
| Reconnect / restart | Reconcile from broker order book, trades and positions before accepting new orders. |
| Duplicate orders | The broker does not deduplicate `user_order_id`. After a timeout or 5xx, query the order book before any retry. |
| Gate state lost on restart | Rebuild peak/trade count from the event log and broker trades (planned). |
| Rate limits (10 orders/s) | Throttle in the adapter. |

Details of the broker API: `docs/stocko/NOTES.md`. Items marked UNVERIFIED there must be tested on UAT.
