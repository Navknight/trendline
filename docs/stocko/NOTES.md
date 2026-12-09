# Stocko / InCred Money API: implementation notes

Authoritative sources: `openapi.json` and `api-docs-full.txt` in this folder (copied from
https://www.incredmoney.ai/api-docs/). Anything marked UNVERIFIED must be tested on UAT.

- Prod REST `https://api.stocko.in`, UAT `https://alphaapi.sasonline.in`.
- Auth: OAuth2 auth-code. GET /oauth2/auth (browser login + 2FA) then POST /oauth2/token (Basic client_id:secret,
  form grant_type=authorization_code, code, redirect_uri). Bearer token expires 03:00 IST daily; no refresh, no revoke.
- Orders from a registered static IPv4 only (else 403, error_code 40300). 10 new orders/sec. 10,000 REST calls/min.
- REST: POST/PUT /api/v1/orders, DELETE /api/v1/orders/{oms_order_id}?client_id=, GET /api/v1/orders?type=pending|completed,
  GET /api/v1/trades, GET /api/v1/positions?type=live, GET /api/v1/funds/view?client_id=&type=all.
  Envelope {status,message,data}; some endpoints use {error:{code,message},result}.
  quantity is in units (multiple of lot size), price multiple of tick (0.05 NIFTY options).
  user_order_id is NOT deduplicated: after a timeout/5xx, check the order book before retrying.
- Use LIMIT (or SL with aggressive price) only. Docs list MARKET but a third party says it is rejected (CONFLICT).
- WebSocket `wss://api.stocko.in/ws/v1/feeds?token=<access_token>`: JSON text in, binary out, big-endian. Prices /100.
  Subscribe {"a":"subscribe","v":[[exch_code,token],...],"m":"marketdata"}; exch codes NSE1 NFO2 MCX4 BSE6 BFO7.
  Heartbeat {"a":"h","v":[],"m":""} every 8-10 s; resubscribe after reconnect.
  Mode 1 (marketdata, 102 B): 0 mode,1 exch,2-5 token,6-9 LTP,10-13 LTT,14-17 LTQ,18-21 vol,22-25 bid,26-29 bidqty,
  30-33 ask,34-37 askqty,38-45 totbuy(i64),46-53 totsell(i64),54-57 ATP,58-61 exch ts,62-77 OHLC,78-85 52wk H/L,
  86-93 price band,94-97 OI,98-101 day-start OI. Compact (42 B) and snapquote (166 B) also exist; see docs.
  Order/trade updates: subscribe {"a":"subscribe","v":["<client_id>","web"],"m":"updates"}; frames mode 11 (order) /
  12 (trade), JSON payload starts at byte 5. Status spellings vary: compare case/separator-insensitively.
- Instrument master: GET /api/v1/contract/Compact?info=download. Format UNVERIFIED.
- No official SDK. No historical candles (build from ticks).
