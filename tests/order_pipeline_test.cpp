#include <gtest/gtest.h>

#include "trendline/order_pipeline.hpp"
#include "trendline/paper_broker.hpp"
#include "trendline/pnl_tracker.hpp"
#include "test_helpers.hpp"

using namespace trendline;
using trendline::tltest::limit;

namespace {
struct Rig {
  PaperBroker broker;
  RiskGate gate;
  PnlTracker pnl{broker, gate};
  InMemoryEventLog log;
  OrderPipeline pipe{gate, broker, log};
};
}  // namespace

TEST(OrderPipeline, AllowedOrderReachesBrokerAndIsLogged) {
  Rig r;
  r.broker.feed_tick({1, 100, 1});
  auto s = r.pipe.submit(limit(Side::Buy, 75, 100), 2);
  EXPECT_TRUE(s.decision.allowed);
  EXPECT_FALSE(s.order_id.empty());
  EXPECT_EQ(r.broker.order_book().size(), 1u);
  ASSERT_EQ(r.log.events().size(), 1u);
  EXPECT_EQ(r.log.events()[0].get("allowed"), "true");
  EXPECT_EQ(r.log.events()[0].get("order_id"), s.order_id);
}

TEST(OrderPipeline, MarketOrdersRejectedBeforeBroker) {
  Rig r;
  auto o = limit(Side::Buy, 75, 100);
  o.type = OrderType::Market;
  auto s = r.pipe.submit(o, 1);
  EXPECT_FALSE(s.decision.allowed);
  EXPECT_TRUE(r.broker.order_book().empty());
  EXPECT_EQ(r.log.events()[0].get("allowed"), "false");
}

TEST(OrderPipeline, BlockedOrderNeverReachesBrokerButIsLogged) {
  Rig r;
  r.gate.on_pnl(-15000, 1);
  auto s = r.pipe.submit(limit(Side::Buy, 75, 100), 2);
  EXPECT_FALSE(s.decision.allowed);
  EXPECT_TRUE(s.order_id.empty());
  EXPECT_TRUE(r.broker.order_book().empty());
  EXPECT_EQ(r.log.events()[0].get("reason"), "Max daily loss reached");
}

TEST(OrderPipeline, BrokerRejectionSurfaced) {
  Rig r;
  auto s = r.pipe.submit(limit(Side::Buy, 10, 100), 1);  // bad lot size
  EXPECT_TRUE(s.decision.allowed);
  EXPECT_FALSE(s.broker_error.empty());
  EXPECT_EQ(r.log.events()[0].get("broker_error"), s.broker_error);
}

TEST(OrderPipeline, ExitDerivedFromPositionsNotCallerFlag) {
  Rig r;
  r.broker.feed_tick({1, 100, 1});
  r.pipe.submit(limit(Side::Buy, 75, 100), 2);
  r.gate.on_pnl(-15000, 3);  // lock
  // Mislabelled entry (flag says reducing, but it is a new buy) is blocked.
  auto bad = limit(Side::Buy, 75, 100);
  bad.reduces_position = true;
  EXPECT_FALSE(r.pipe.submit(bad, 4).decision.allowed);
  // Real exit without the flag is allowed.
  EXPECT_TRUE(r.pipe.submit(limit(Side::Sell, 75, 100), 5).decision.allowed);
  // Over-sizing beyond the position (a flip) is not a pure exit.
  EXPECT_FALSE(r.pipe.submit(limit(Side::Sell, 75, 100), 6).decision.allowed);
}

TEST(OrderPipeline, OverrideAndCancelAreLogged) {
  Rig r;
  EXPECT_FALSE(r.pipe.request_override("", 1));
  EXPECT_TRUE(r.pipe.request_override("because", 2));
  auto s = r.pipe.submit(limit(Side::Buy, 75, 50), 3);  // rests (no tick)
  EXPECT_TRUE(r.pipe.cancel(s.order_id, 4));
  ASSERT_EQ(r.log.events().size(), 4u);
  EXPECT_EQ(r.log.events()[0].get("accepted"), "false");
  EXPECT_EQ(r.log.events()[1].get("accepted"), "true");
  EXPECT_EQ(r.log.events()[3].kind, "cancel");
}
