#include <gtest/gtest.h>

#include "trendline/backtest/bars.hpp"

using namespace trendline::backtest;

static MarketTick tk(long t, double p, double v, const char* sym = "A") {
  return MarketTick{t, sym, p, v};
}

TEST(BarAggregator, BuildsOhlcvAndEmitsOnNextBucket) {
  BarAggregator agg(60);
  EXPECT_FALSE(agg.on_tick(tk(0, 100, 1)));
  EXPECT_FALSE(agg.on_tick(tk(30, 105, 2)));
  EXPECT_FALSE(agg.on_tick(tk(59, 99, 3)));
  auto b = agg.on_tick(tk(60, 101, 4));
  ASSERT_TRUE(b);
  EXPECT_EQ(b->symbol, "A");
  EXPECT_EQ(b->start, 0);
  EXPECT_EQ(b->length, 60);
  EXPECT_DOUBLE_EQ(b->open, 100);
  EXPECT_DOUBLE_EQ(b->high, 105);
  EXPECT_DOUBLE_EQ(b->low, 99);
  EXPECT_DOUBLE_EQ(b->close, 99);
  EXPECT_DOUBLE_EQ(b->volume, 6);
  EXPECT_EQ(b->ticks, 3);
  const Bar* cur = agg.current("A");
  ASSERT_NE(cur, nullptr);
  EXPECT_EQ(cur->start, 60);
  EXPECT_DOUBLE_EQ(cur->open, 101);
}

TEST(BarAggregator, BucketsAreAlignedToEpoch) {
  EXPECT_EQ(BarAggregator::bucket_start(125, 60), 120);
  EXPECT_EQ(BarAggregator::bucket_start(120, 60), 120);
  EXPECT_EQ(BarAggregator::bucket_start(-1, 60), -60);
  BarAggregator agg(300);
  agg.on_tick(tk(1000, 1, 1));  // bucket 900
  auto b = agg.on_tick(tk(1200, 2, 1));
  ASSERT_TRUE(b);
  EXPECT_EQ(b->start, 900);
}

TEST(BarAggregator, GapsProduceNoEmptyBars) {
  BarAggregator agg(60);
  agg.on_tick(tk(0, 1, 1));
  auto b = agg.on_tick(tk(600, 2, 1));
  ASSERT_TRUE(b);
  EXPECT_EQ(b->start, 0);
  auto b2 = agg.on_tick(tk(660, 3, 1));
  ASSERT_TRUE(b2);
  EXPECT_EQ(b2->start, 600);  // nothing for the empty minutes in between
}

TEST(BarAggregator, SymbolsAreIndependent) {
  BarAggregator agg(60);
  agg.on_tick(tk(0, 10, 1, "A"));
  agg.on_tick(tk(10, 20, 1, "B"));
  EXPECT_FALSE(agg.on_tick(tk(20, 11, 1, "A")));
  auto a = agg.on_tick(tk(61, 12, 1, "A"));
  ASSERT_TRUE(a);
  EXPECT_EQ(a->symbol, "A");
  EXPECT_DOUBLE_EQ(a->high, 11);
  ASSERT_NE(agg.current("B"), nullptr);
  EXPECT_DOUBLE_EQ(agg.current("B")->close, 20);
}

TEST(BarAggregator, FlushEmitsPartialBarsAndClears) {
  BarAggregator agg(60);
  agg.on_tick(tk(0, 10, 1, "B"));
  agg.on_tick(tk(5, 11, 2, "A"));
  auto v = agg.flush();
  ASSERT_EQ(v.size(), 2u);
  EXPECT_EQ(v[0].symbol, "A");
  EXPECT_EQ(v[1].symbol, "B");
  EXPECT_TRUE(agg.flush().empty());
  EXPECT_EQ(agg.current("A"), nullptr);
}

TEST(BarAggregator, OneSecondBars) {
  BarAggregator agg(1);
  agg.on_tick(tk(5, 1, 1));
  auto b = agg.on_tick(tk(6, 2, 1));
  ASSERT_TRUE(b);
  EXPECT_EQ(b->start, 5);
}
