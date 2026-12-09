#include <gtest/gtest.h>

#include "trendline/paper_broker.hpp"
#include "test_helpers.hpp"

using namespace trendline;
using trendline::tltest::limit;

static PaperConfig exact() {
  PaperConfig c;
  c.brokerage_per_order = 20;
  c.stt_sell_rate = 0.001;
  c.slippage_points = 0;
  return c;
}

TEST(PaperBroker, RejectsMarketOrders) {
  PaperBroker b(exact());
  auto o = limit(Side::Buy, 75, 100);
  o.type = OrderType::Market;
  auto r = b.place_order(o, 1);
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(b.order_book().back().status, OrderStatus::Rejected);
}

TEST(PaperBroker, RejectsBadQtyAndPrice) {
  PaperBroker b(exact());
  EXPECT_FALSE(b.place_order(limit(Side::Buy, 10, 100), 1).ok);  // not a lot multiple
  EXPECT_FALSE(b.place_order(limit(Side::Buy, 0, 100), 1).ok);
  EXPECT_FALSE(b.place_order(limit(Side::Buy, 75, 0), 1).ok);
}

TEST(PaperBroker, BuyLimitRestsUntilPriceCrosses) {
  PaperBroker b(exact());
  b.feed_tick({1, 105, 1});
  auto r = b.place_order(limit(Side::Buy, 75, 100), 2);
  ASSERT_TRUE(r.ok);
  EXPECT_EQ(b.order_book()[0].status, OrderStatus::Open);
  b.feed_tick({1, 101, 3});
  EXPECT_EQ(b.order_book()[0].status, OrderStatus::Open);
  b.feed_tick({1, 100, 4});
  EXPECT_EQ(b.order_book()[0].status, OrderStatus::Filled);
  EXPECT_EQ(b.positions()[0].net_qty, 75);
  EXPECT_DOUBLE_EQ(b.positions()[0].avg_price, 100);
}

TEST(PaperBroker, MarketableOrderFillsImmediatelyAtLtp) {
  PaperBroker b(exact());
  b.feed_tick({1, 98, 1});
  b.place_order(limit(Side::Buy, 75, 100), 2);
  EXPECT_DOUBLE_EQ(b.order_book()[0].avg_fill_price, 98);  // price improvement
}

TEST(PaperBroker, SlippageCappedByLimit) {
  auto c = exact();
  c.slippage_points = 5;
  PaperBroker b(c);
  b.feed_tick({1, 98, 1});
  b.place_order(limit(Side::Buy, 75, 100), 2);
  EXPECT_DOUBLE_EQ(b.order_book()[0].avg_fill_price, 100);  // 103 capped at limit
}

TEST(PaperBroker, CancelOnlyOpenOrders) {
  PaperBroker b(exact());
  auto r = b.place_order(limit(Side::Buy, 75, 100), 1);
  EXPECT_TRUE(b.cancel_order(r.order_id, 2));
  EXPECT_FALSE(b.cancel_order(r.order_id, 3));
  EXPECT_FALSE(b.cancel_order("nope", 3));
  b.feed_tick({1, 90, 4});
  EXPECT_TRUE(b.positions().empty());
}

TEST(PaperBroker, RoundTripPnlAndCosts) {
  PaperBroker b(exact());
  b.feed_tick({1, 100, 1});
  b.place_order(limit(Side::Buy, 75, 100), 1);
  b.feed_tick({1, 120, 2});
  EXPECT_DOUBLE_EQ(b.positions()[0].unrealised(), 1500);
  b.place_order(limit(Side::Sell, 75, 120), 3);
  const auto p = b.positions()[0];
  EXPECT_EQ(p.net_qty, 0);
  EXPECT_DOUBLE_EQ(p.realised, 1500);
  // brokerage 2*20 + STT 0.1% * 120 * 75 = 9
  EXPECT_DOUBLE_EQ(p.fees, 49);
  EXPECT_DOUBLE_EQ(b.realised_net(), 1451);
}

TEST(PaperBroker, ShortAndFlip) {
  PaperBroker b(exact());
  b.feed_tick({1, 100, 1});
  b.place_order(limit(Side::Sell, 75, 100), 1);
  EXPECT_EQ(b.positions()[0].net_qty, -75);
  b.feed_tick({1, 90, 2});
  EXPECT_DOUBLE_EQ(b.positions()[0].unrealised(), 750);
  b.place_order(limit(Side::Buy, 150, 90), 3);  // closes 75, opens 75 long
  const auto p = b.positions()[0];
  EXPECT_EQ(p.net_qty, 75);
  EXPECT_DOUBLE_EQ(p.realised, 750);
  EXPECT_DOUBLE_EQ(p.avg_price, 90);
}

TEST(PaperBroker, FillCallbackFlags) {
  PaperBroker b(exact());
  std::vector<Fill> fills;
  b.subscribe_fills([&](const Fill& f) { fills.push_back(f); });
  b.feed_tick({1, 100, 1});
  b.place_order(limit(Side::Buy, 75, 100), 1);
  b.place_order(limit(Side::Sell, 75, 110), 2);  // not marketable yet? 100 < 110 -> rests
  b.feed_tick({1, 110, 3});
  ASSERT_EQ(fills.size(), 2u);
  EXPECT_TRUE(fills[0].opened_trade);
  EXPECT_EQ(fills[0].closed_qty, 0);
  EXPECT_FALSE(fills[1].opened_trade);
  EXPECT_EQ(fills[1].closed_qty, 75);
  EXPECT_DOUBLE_EQ(fills[1].realised_pnl, 750);
}

TEST(PaperBroker, TickSubscribersSeeUpdatedState) {
  PaperBroker b(exact());
  double seen = 0;
  b.subscribe_ticks([&](const Tick&) { seen = b.positions().empty() ? -1 : b.positions()[0].net_qty; });
  b.feed_tick({1, 100, 1});
  b.place_order(limit(Side::Buy, 75, 99), 1);
  b.feed_tick({1, 99, 2});
  EXPECT_DOUBLE_EQ(seen, 75);  // fill applied before tick callback
}

TEST(PaperBroker, FundsReflectMarginAndRealised) {
  PaperBroker b(exact());
  b.feed_tick({1, 100, 1});
  b.place_order(limit(Side::Buy, 75, 100), 1);
  auto f = b.funds();
  EXPECT_DOUBLE_EQ(f.used_margin, 7500);
  EXPECT_DOUBLE_EQ(f.available, 500000 - 20 - 7500);
}
