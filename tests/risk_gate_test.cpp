#include <gtest/gtest.h>

#include "trendline/risk_gate.hpp"

using namespace trendline;

TEST(RiskGate, AllowsEntriesWhenNothingBreached) {
  RiskGate g;
  g.on_pnl(2000, 100);
  EXPECT_TRUE(g.check({}, 100).allowed);
}

TEST(RiskGate, ProfitGivebackTriggersCooldown) {
  RiskGate g;  // trigger 8k, 30% giveback
  g.on_pnl(12000, 100);
  EXPECT_DOUBLE_EQ(g.floor(), 8400);
  g.on_pnl(8000, 200);  // below floor
  auto d = g.check({}, 201);
  EXPECT_FALSE(d.allowed);
  EXPECT_NE(d.reason.find("Profit protection"), std::string::npos);
}

TEST(RiskGate, ExitsAreNeverBlocked) {
  RiskGate g;
  g.on_pnl(12000, 100);
  g.on_pnl(7000, 200);
  OrderIntent exit;
  exit.reduces_position = true;
  EXPECT_TRUE(g.check(exit, 201).allowed);
}

TEST(RiskGate, FloorNotArmedBelowTrigger) {
  RiskGate g;
  g.on_pnl(5000, 100);
  g.on_pnl(1000, 200);  // big giveback but peak never hit 8k
  EXPECT_TRUE(g.check({}, 201).allowed);
}

TEST(RiskGate, CooldownExpires) {
  RiskGate g;
  g.on_pnl(12000, 100);
  g.on_pnl(7000, 200);
  EXPECT_FALSE(g.check({}, 300).allowed);
  EXPECT_TRUE(g.check({}, 200 + 600).allowed);
}

TEST(RiskGate, OverrideNeedsReasonAndWait) {
  RiskGate g;
  g.on_pnl(12000, 100);
  g.on_pnl(7000, 200);
  EXPECT_FALSE(g.request_override("", 210));
  ASSERT_TRUE(g.request_override("market reversing", 210));
  EXPECT_FALSE(g.check({}, 300).allowed);   // still inside the 120s wait
  EXPECT_TRUE(g.check({}, 331).allowed);    // wait over
  EXPECT_EQ(g.overrides_used(), 1);
}

TEST(RiskGate, MaxDailyLoss) {
  RiskGate g;
  g.on_pnl(-15000, 100);
  EXPECT_FALSE(g.check({}, 101).allowed);
}

TEST(RiskGate, NoReentryRightAfterLoss) {
  RiskGate g;
  g.on_trade_closed(-1000, 100);
  EXPECT_FALSE(g.check({}, 200).allowed);
  EXPECT_TRUE(g.check({}, 400).allowed);
}

TEST(RiskGate, MaxTradesPerDay) {
  RiskConfig c;
  c.max_trades_per_day = 2;
  RiskGate g(c);
  g.on_trade_opened();
  g.on_trade_opened();
  EXPECT_FALSE(g.check({}, 100).allowed);
}

TEST(RiskGate, OverrideDoesNotRelockOnNextTick) {
  RiskGate g;
  g.on_pnl(12000, 100);
  g.on_pnl(7000, 200);
  ASSERT_TRUE(g.request_override("reason", 210));
  ASSERT_TRUE(g.check({}, 331).allowed);
  g.on_pnl(6900, 332);  // still below the old floor
  EXPECT_TRUE(g.check({}, 333).allowed);
}
