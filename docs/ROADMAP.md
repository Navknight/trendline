# Roadmap

## Phases

1. **Core engine [done]** - order pipeline, Risk Gate, paper broker, P&L tracker, event log, unit and end-to-end tests, demo, CI.
2. **Broker adapter [in progress]** - Stocko/InCred REST + WebSocket in `modules/stocko`; verify everything on UAT first.
3. **Backtester [in progress]** - `modules/backtest`, tick replay through the same gate with realistic costs; compare P&L with and without the guard.
4. **Local server and UI [in progress]** - `modules/server`; browser dashboard with live P&L, rule status, cooldown screen, settings, flatten-all, journal. Daily login flow.
5. **Observe-only trial** - run next to real trading, tune thresholds on real behaviour.
6. **Enforcement on** - then strategy plugins (trendline breakout, moving average, opening range), SQLite log, throughput benchmarks.

Planned targets: `trendline_app` (`--demo` mode), `trendline_backtest_cli`; existing: `trendline_demo`.

## Open questions

- **API access:** confirm with InCred (Stocko's new owner) that API access still exists, its fees and rate limits, and whether the trader's account is eligible.
- **Static IP and the Nov 2026 NSE circular:** confirm static-IP eligibility and registration process, whether algo registration/ID is required for this usage, and what applies to a home laptop connection.
- **Instrument file format:** `GET /api/v1/contract/Compact?info=download` is UNVERIFIED; inspect on UAT.
- **UAT testing:** MARKET order behaviour (docs vs third party conflict), order status spellings, WebSocket packet layouts, `user_order_id` behaviour on retries.
- **Manual-order coverage:** if the trader keeps using the broker app, the guard can only observe and auto-square-off, not block. Decide the policy.
- **Gate persistence:** how to restore peak/trade count after a restart.
