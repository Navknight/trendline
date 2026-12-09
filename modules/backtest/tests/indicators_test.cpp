#include <gtest/gtest.h>

#include "trendline/backtest/indicators.hpp"
#include "trendline/backtest/strategy.hpp"

using namespace trendline;
using namespace trendline::backtest;

TEST(Sma, RollingMeanAndReadiness) {
  Sma s(3);
  s.push(1);
  s.push(2);
  EXPECT_FALSE(s.ready());
  s.push(3);
  ASSERT_TRUE(s.ready());
  EXPECT_DOUBLE_EQ(s.value(), 2);
  s.push(4);
  EXPECT_DOUBLE_EQ(s.value(), 3);
  s.push(5);
  EXPECT_DOUBLE_EQ(s.value(), 4);
  s.push(2);  // window 4,5,2
  EXPECT_NEAR(s.value(), 11.0 / 3, 1e-12);
}

TEST(Ema, SeededWithSmaThenAlphaTwoOverNPlusOne) {
  Ema e(3);  // alpha = 0.5
  e.push(1);
  e.push(2);
  EXPECT_FALSE(e.ready());
  e.push(3);
  ASSERT_TRUE(e.ready());
  EXPECT_DOUBLE_EQ(e.value(), 2);  // SMA seed
  e.push(4);
  EXPECT_DOUBLE_EQ(e.value(), 3);  // .5*4 + .5*2
  e.push(5);
  EXPECT_DOUBLE_EQ(e.value(), 4);
  e.push(2);
  EXPECT_DOUBLE_EQ(e.value(), 3);
}

TEST(Ema, Period5Alpha) {
  Ema e(5);  // alpha = 1/3
  for (double x : {2.0, 4.0, 6.0, 8.0, 10.0}) e.push(x);
  EXPECT_DOUBLE_EQ(e.value(), 6);
  e.push(12);  // 12/3 + 6*2/3 = 8
  EXPECT_NEAR(e.value(), 8, 1e-12);
}

TEST(Atr, WilderSmoothing) {
  Atr a(3);
  a.push(10, 8, 9);    // TR = 2 (no previous close)
  a.push(11, 9, 10);   // max(2, |11-9|, |9-9|) = 2
  EXPECT_FALSE(a.ready());
  a.push(13, 10, 12);  // max(3, |13-10|, |10-10|) = 3
  ASSERT_TRUE(a.ready());
  EXPECT_NEAR(a.value(), 7.0 / 3, 1e-12);
  a.push(12, 9, 10);   // TR = max(3, |12-12|, |9-12|) = 3 -> (7/3*2 + 3)/3
  EXPECT_NEAR(a.value(), 23.0 / 9, 1e-12);
}

TEST(Atr, GapCountsInTrueRange) {
  Atr a(1);
  a.push(10, 9, 9.5);
  EXPECT_DOUBLE_EQ(a.value(), 1);
  a.push(14, 13, 13.5);  // gap up: |14-9.5| = 4.5
  EXPECT_DOUBLE_EQ(a.value(), 4.5);
}

TEST(Atr, AcceptsBar) {
  Atr a(1);
  Bar b;
  b.high = 5;
  b.low = 3;
  b.close = 4;
  a.push(b);
  EXPECT_DOUBLE_EQ(a.value(), 2);
}

TEST(RollingHighLow, WindowExtremes) {
  RollingHigh h(3);
  RollingLow l(3);
  double xs[] = {5, 3, 4, 1, 2, 6, 7};
  double expect_hi[] = {0, 0, 5, 4, 4, 6, 7};
  double expect_lo[] = {0, 0, 3, 1, 1, 1, 2};
  for (int i = 0; i < 7; ++i) {
    h.push(xs[i]);
    l.push(xs[i]);
    if (i >= 2) {
      ASSERT_TRUE(h.ready());
      EXPECT_DOUBLE_EQ(h.value(), expect_hi[i]) << i;
      EXPECT_DOUBLE_EQ(l.value(), expect_lo[i]) << i;
    } else {
      EXPECT_FALSE(h.ready());
    }
  }
}

TEST(RollingHigh, WindowOfOneTracksLatest) {
  RollingHigh h(1);
  h.push(3);
  h.push(1);
  EXPECT_DOUBLE_EQ(h.value(), 1);
}

TEST(Indicators, Deterministic) {
  auto run = [] {
    Ema e(7);
    Atr a(5);
    double acc = 0;
    for (int i = 0; i < 100; ++i) {
      const double x = 100 + (i * 37 % 11);
      e.push(x);
      a.push(x + 1, x - 1, x);
      acc += e.value() + a.value();
    }
    return acc;
  };
  EXPECT_EQ(run(), run());
}

TEST(AggressiveLimit, MarketableAndTickAligned) {
  const double b = aggressive_limit(Side::Buy, 100.0, 0.01, 0.05);
  const double s = aggressive_limit(Side::Sell, 100.0, 0.01, 0.05);
  EXPECT_NEAR(b, 101.0, 1e-9);
  EXPECT_NEAR(s, 99.0, 1e-9);
  EXPECT_GE(aggressive_limit(Side::Buy, 100.03, 0.001, 0.05), 100.03);  // rounded outward
  EXPECT_LE(aggressive_limit(Side::Sell, 100.03, 0.001, 0.05), 100.03);
  EXPECT_GT(aggressive_limit(Side::Sell, 0.01, 0.5, 0.05), 0);  // never non-positive
}
