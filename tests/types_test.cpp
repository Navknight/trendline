#include <gtest/gtest.h>

#include "trendline/risk_gate.hpp"
#include "test_helpers.hpp"

using namespace trendline;

TEST(Types, DefaultsAreLimitIntraday) {
  OrderIntent o;
  EXPECT_EQ(o.type, OrderType::Limit);
  EXPECT_EQ(o.product, Product::Intraday);
  EXPECT_FALSE(o.reduces_position);
}

TEST(Types, PositionPnl) {
  Position p;
  p.net_qty = -10;
  p.avg_price = 100;
  p.last_price = 90;
  p.realised = 50;
  p.fees = 20;
  EXPECT_DOUBLE_EQ(p.unrealised(), 100);
  EXPECT_DOUBLE_EQ(p.net_pnl(), 130);
}

TEST(Types, ExtendedIntentStillWorksWithGate) {
  RiskGate g;
  EXPECT_TRUE(g.check(tltest::limit(Side::Buy, 75, 100), 1).allowed);
}
