#include <gtest/gtest.h>

#include "test_helpers.hpp"
#include "trendline/ist_time.hpp"
#include "trendline/risk_gate.hpp"

using namespace trendline;

namespace {
// 2026-12-09 00:00 IST
const Seconds kDay = 1796754600;  // computed: see IstTime.KnownDate
Seconds at(int h, int m) { return ist::day_start(kDay) + h * 3600 + m * 60; }
OrderIntent entry(int qty = 75) { return tltest::limit(Side::Buy, qty, 100); }
}  // namespace

TEST(IstTime, KnownDate) {
  // 2026-12-09 12:00 IST == 06:30 UTC
  EXPECT_EQ(ist::date_string(kDay + 12 * 3600), "2026-12-09");
  EXPECT_EQ(ist::day_start(kDay + 12 * 3600), kDay);
  EXPECT_EQ(ist::minute_of_day(kDay + 9 * 3600 + 15 * 60), 555);
  EXPECT_EQ(ist::weekday(kDay + 3600), 3);  // Wednesday
  // 23:59 UTC is already the next day in IST
  EXPECT_EQ(ist::date_string(kDay - 1), "2026-12-08");
  EXPECT_EQ(ist::next_day_start(kDay + 5), kDay + 86400);
  EXPECT_EQ(ist::date_string(0), "1970-01-01");
}

TEST(RiskRules, DefaultsChangeNothing) {
  RiskGate g;
  g.on_trade_closed(-100, 10);
  g.on_trade_opened(300);
  g.set_open_lots(50);
  EXPECT_TRUE(g.check(entry(10000), at(3, 0) + 1000).allowed);  // no window, no lots cap
}

TEST(RiskRules, AntiAveragingBlocksLargerSizeAfterLoss) {
  RiskConfig c;
  c.no_increase_after_loss = true;
  c.reentry_after_loss_seconds = 0;
  RiskGate g(c);
  g.on_trade_opened(75);
  EXPECT_TRUE(g.check(entry(150), 100).allowed);  // no loss yet
  g.on_trade_closed(-500, 200);
  auto d = g.check(entry(150), 300);
  EXPECT_FALSE(d.allowed);
  EXPECT_NE(d.reason.find("increase"), std::string::npos);
  EXPECT_TRUE(g.check(entry(75), 300).allowed);
  g.set_open_lots(1);
  EXPECT_FALSE(g.check(entry(75), 300).allowed);  // adding to an open position
  g.set_open_lots(0);
  g.on_trade_closed(+200, 400);  // a win resets
  EXPECT_TRUE(g.check(entry(150), 500).allowed);
}

TEST(RiskRules, MaxOpenLots) {
  RiskConfig c;
  c.max_open_lots = 3;
  RiskGate g(c);
  g.set_open_lots(2);
  EXPECT_TRUE(g.check(entry(75), 1).allowed);   // 1 lot -> 3
  EXPECT_FALSE(g.check(entry(150), 1).allowed);  // 2 lots -> 4
  OrderIntent exit = entry(150);
  exit.reduces_position = true;
  EXPECT_TRUE(g.check(exit, 1).allowed);
}

TEST(RiskRules, ExpiryDayTightensLimits) {
  RiskConfig c;
  c.expiry_day_mode = true;
  c.expiry_max_daily_loss = 5000;
  c.expiry_max_trades_per_day = 2;
  c.expiry_max_open_lots = 1;
  RiskGate g(c);
  OrderIntent o = entry(75);
  o.instrument.expiry = at(15, 30);  // expires today
  EXPECT_TRUE(g.check(o, at(10, 0)).allowed);
  EXPECT_TRUE(g.expiry_day());
  EXPECT_DOUBLE_EQ(g.floor(), -5000);
  g.set_open_lots(1);
  EXPECT_FALSE(g.check(o, at(10, 0)).allowed);
  g.set_open_lots(0);
  g.on_trade_opened();
  g.on_trade_opened();
  auto d = g.check(o, at(10, 0));
  EXPECT_FALSE(d.allowed);
  EXPECT_NE(d.reason.find("expiry"), std::string::npos);
  g.on_pnl(-5000, at(10, 5));
  EXPECT_TRUE(g.locked(at(10, 6)));
}

TEST(RiskRules, ExpiryModeIgnoredOnOtherDaysOrWhenOff) {
  RiskConfig c;
  c.expiry_day_mode = true;
  RiskGate g(c);
  OrderIntent o = entry();
  o.instrument.expiry = at(15, 30) + 86400;
  g.check(o, at(10, 0));
  EXPECT_FALSE(g.expiry_day());
  RiskGate off;  // mode disabled: set_expiry_day has no effect
  off.set_expiry_day(true);
  EXPECT_DOUBLE_EQ(off.floor(), -15000);
}

TEST(RiskRules, TradingWindow) {
  RiskConfig c;
  c.trading_window = true;
  c.entry_start_minute_ist = ist::hhmm(9, 20);
  c.entry_end_minute_ist = ist::hhmm(15, 0);
  RiskGate g(c);
  EXPECT_FALSE(g.check(entry(), at(9, 19)).allowed);
  EXPECT_TRUE(g.check(entry(), at(9, 20)).allowed);
  EXPECT_TRUE(g.check(entry(), at(14, 59)).allowed);
  auto d = g.check(entry(), at(15, 0));
  EXPECT_FALSE(d.allowed);
  EXPECT_NE(d.reason.find("09:20-15:00"), std::string::npos);
  OrderIntent exit = entry();
  exit.reduces_position = true;
  EXPECT_TRUE(g.check(exit, at(15, 20)).allowed);
}

TEST(RiskRules, LockStaysUntilNextDay) {
  RiskConfig c;
  c.lock_until_next_day = true;
  RiskGate g(c);
  g.on_pnl(-15000, at(11, 0));
  EXPECT_TRUE(g.locked(at(14, 0)));  // well past the 10 min cooldown
  EXPECT_FALSE(g.request_override("revenge", at(14, 0)));
  EXPECT_FALSE(g.check(entry(), at(15, 0)).allowed);
  EXPECT_FALSE(g.locked(at(0, 0) + 86400));
  EXPECT_EQ(g.snapshot(at(23, 0)).cooldown_remaining, 3600);
}

TEST(RiskRules, DayLockOverrideAllowedWhenConfigured) {
  RiskConfig c;
  c.lock_until_next_day = true;
  c.allow_override_on_day_lock = true;
  RiskGate g(c);
  g.on_pnl(-15000, at(11, 0));
  ASSERT_TRUE(g.request_override("plan B", at(11, 1)));
  EXPECT_TRUE(g.check(entry(), at(11, 1) + c.override_wait_seconds).allowed);
  EXPECT_EQ(g.overrides_used(), 1);
}

TEST(RiskRules, SnapshotAndOverrideRebase) {
  RiskGate g;
  g.on_pnl(12000, 100);
  g.on_trade_opened();
  g.on_pnl(8000, 200);  // lock
  auto s = g.snapshot(250);
  EXPECT_TRUE(s.locked);
  EXPECT_DOUBLE_EQ(s.peak, 12000);
  EXPECT_DOUBLE_EQ(s.floor, 8400);
  EXPECT_DOUBLE_EQ(s.pnl, 8000);
  EXPECT_EQ(s.cooldown_remaining, 550);
  EXPECT_EQ(s.trades, 1);
  EXPECT_NE(s.reason.find("Profit protection"), std::string::npos);
  ASSERT_TRUE(g.request_override("reason", 250));
  EXPECT_TRUE(g.snapshot(250).override_pending);
  EXPECT_EQ(g.snapshot(250).override_ready_in, 120);
  EXPECT_TRUE(g.check(entry(), 400).allowed);
  s = g.snapshot(400);
  EXPECT_FALSE(s.locked);
  EXPECT_EQ(s.overrides, 1);
  EXPECT_DOUBLE_EQ(s.peak, 8000);  // rebased
  EXPECT_EQ(g.snapshot().overrides, 1);
}

TEST(RiskRules, ResetDay) {
  RiskGate g;
  g.on_pnl(-15000, 100);
  g.on_trade_opened();
  g.reset_day();
  auto s = g.snapshot(101);
  EXPECT_FALSE(s.locked);
  EXPECT_EQ(s.trades, 0);
  EXPECT_DOUBLE_EQ(s.pnl, 0);
}
