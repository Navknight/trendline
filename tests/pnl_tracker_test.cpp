#include <gtest/gtest.h>

#include "trendline/paper_broker.hpp"
#include "trendline/pnl_tracker.hpp"
#include "test_helpers.hpp"

using namespace trendline;
using trendline::tltest::limit;

static PaperConfig exact() {
  PaperConfig c;
  c.brokerage_per_order = 0;
  c.stt_sell_rate = 0;
  c.slippage_points = 0;
  return c;
}

TEST(PnlTracker, MarksToMarketAndFeedsGate) {
  PaperBroker b(exact());
  RiskGate g;
  PnlTracker t(b, g);
  b.feed_tick({1, 100, 1});
  b.place_order(limit(Side::Buy, 75, 100), 1);
  b.feed_tick({1, 260, 2});
  EXPECT_DOUBLE_EQ(t.day_pnl(), 12000);
  EXPECT_DOUBLE_EQ(g.peak_pnl(), 12000);
  b.feed_tick({1, 200, 3});  // 7500 < floor 8400
  EXPECT_TRUE(g.locked(3));
  EXPECT_DOUBLE_EQ(t.peak_pnl(), 12000);
}

TEST(PnlTracker, ClosedLosingTradeStartsReentryWait) {
  PaperBroker b(exact());
  RiskGate g;
  PnlTracker t(b, g);
  b.feed_tick({1, 100, 1});
  b.place_order(limit(Side::Buy, 75, 100), 1);
  b.place_order(limit(Side::Sell, 75, 90), 2);  // marketable only if ltp>=90: 100 ok
  // sell filled at 100 (profit). Make a loss instead:
  b.feed_tick({1, 80, 3});
  b.place_order(limit(Side::Buy, 75, 80), 4);
  b.feed_tick({1, 70, 5});
  b.place_order(limit(Side::Sell, 75, 70), 6);  // realises -750
  EXPECT_FALSE(g.check({}, 100).allowed);       // within re-entry window
  EXPECT_TRUE(g.check({}, 6 + 300).allowed);
}

TEST(PnlTracker, CountsOpenedTrades) {
  PaperBroker b(exact());
  RiskConfig c;
  c.max_trades_per_day = 2;
  RiskGate g(c);
  PnlTracker t(b, g);
  b.feed_tick({1, 100, 1});
  b.place_order(limit(Side::Buy, 75, 100), 1);
  b.place_order(limit(Side::Sell, 75, 100), 2);
  b.place_order(limit(Side::Buy, 75, 100), 3);
  EXPECT_FALSE(g.check({}, 4).allowed);
}

TEST(PnlTracker, IncludesCosts) {
  auto c = exact();
  c.brokerage_per_order = 20;
  PaperBroker b(c);
  RiskGate g;
  PnlTracker t(b, g);
  b.feed_tick({1, 100, 1});
  b.place_order(limit(Side::Buy, 75, 100), 1);
  EXPECT_DOUBLE_EQ(t.day_pnl(), -20);
}
