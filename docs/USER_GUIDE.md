# User Guide

This guide is for the trader. No programming is needed.

> Status: the guard logic works and can be seen in the demo. The browser screen and live broker connection are still being built, so the steps below describe the intended daily routine. Not financial advice. Practise in paper mode first.

## Daily routine

1. **Start the app** before the market opens (about 9:00).
2. **Log in to your broker.** Your broker's login expires every night at 3:00 AM, so this is needed every morning. You will sign in on the broker's page with your normal password and 2FA.
3. **Check your rules** (see below) and change them only before the market opens, not during a trade.
4. **Place all your orders through Trendline**, not the broker's own app. Orders placed elsewhere cannot be stopped.
5. During the day, watch the numbers: today's profit, your peak, and your protected floor.
6. **After 3:30 PM**, read the end-of-day journal.

## Your rules

- **Profit lock:** once your profit reaches the trigger (for example 8,000), the app protects it. It will not let you give back more than the set share (for example 30% of your best profit).
- **Maximum daily loss:** a limit on how much you can lose in a day.
- **Maximum trades per day.**
- **Wait after a loss:** a short pause before entering again after a losing trade.
- **Cooldown length:** how long new trades are blocked after a rule is hit.

## What the cooldown means

When you hit the profit floor or the loss limit, the app shows a message such as "Peak 12,000, now 8,400" and blocks **new** trades for a set time (for example 10 minutes). Closing existing trades is always allowed. Use the time to step away.

## How to override

If you really want to trade during a cooldown:

1. Type a reason. It cannot be empty.
2. Wait for the timer (for example 2 minutes).
3. Try your order again. It will now go through.

Each override is recorded and counted in your journal. The delay is deliberate: most urges pass in two minutes.

## End-of-day journal

The app records every order, every blocked order and every override. The journal is meant to show your profit through the day, your best point versus where you closed (money left on the table), and how many overrides you used. At present the record is saved as a text file (`.jsonl`) and a summary screen is planned.

## If something goes wrong

- "Not logged in": log in again with the broker.
- Orders rejected with a network or IP message: your internet address may have changed; the broker only accepts orders from a registered address. Contact the broker.
- App closed during the day: restart it and log in; it will check your open positions first.
