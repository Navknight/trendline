#include <gtest/gtest.h>

#include "trendline/black_scholes.hpp"

using namespace trendline;
using trendline::bs::implied_vol;

// Reference (Hull): S=42, K=40, r=10%, sigma=20%, T=0.5 -> call 4.7594, put 0.8086.
TEST(BlackScholes, HullExamplePrices) {
  EXPECT_NEAR(bs::price(OptionType::Call, 42, 40, 0.5, 0.10, 0.20), 4.7594, 1e-3);
  EXPECT_NEAR(bs::price(OptionType::Put, 42, 40, 0.5, 0.10, 0.20), 0.8086, 1e-3);
}

TEST(BlackScholes, PutCallParity) {
  const double S = 24500, K = 24400, T = 0.04, r = 0.07, v = 0.15, q = 0.0;
  const double c = bs::price(OptionType::Call, S, K, T, r, v, q);
  const double p = bs::price(OptionType::Put, S, K, T, r, v, q);
  EXPECT_NEAR(c - p, S - K * std::exp(-r * T), 1e-6);
}

TEST(BlackScholes, AtmDeltaAndBounds) {
  // ATM, r=0: d1 = 0.5*sigma*sqrt(T) -> delta slightly above 0.5.
  const double d = bs::delta(OptionType::Call, 100, 100, 1.0, 0.0, 0.2);
  EXPECT_NEAR(d, 0.5398, 1e-3);
  EXPECT_NEAR(bs::delta(OptionType::Put, 100, 100, 1.0, 0.0, 0.2), d - 1.0, 1e-12);
  EXPECT_NEAR(bs::delta(OptionType::Call, 200, 100, 0.1, 0.0, 0.2), 1.0, 1e-6);
  EXPECT_NEAR(bs::delta(OptionType::Call, 50, 100, 0.1, 0.0, 0.2), 0.0, 1e-6);
}

TEST(BlackScholes, ExpiredAndDegenerate) {
  EXPECT_DOUBLE_EQ(bs::price(OptionType::Call, 105, 100, 0, 0.07, 0.2), 5);
  EXPECT_DOUBLE_EQ(bs::price(OptionType::Put, 105, 100, 0, 0.07, 0.2), 0);
  EXPECT_DOUBLE_EQ(bs::delta(OptionType::Put, 90, 100, 0, 0.07, 0.2), -1);
}

TEST(BlackScholes, ImpliedVolRecoversInput) {
  for (double vol : {0.08, 0.15, 0.35, 0.9}) {
    for (OptionType ty : {OptionType::Call, OptionType::Put}) {
      const double px = bs::price(ty, 24500, 24600, 0.05, 0.07, vol);
      EXPECT_NEAR(implied_vol(ty, px, 24500, 24600, 0.05, 0.07), vol, 1e-5);
    }
  }
}

TEST(BlackScholes, ImpliedVolRejectsImpossiblePrices) {
  EXPECT_TRUE(std::isnan(implied_vol(OptionType::Call, 0.0, 100, 100, 0.1, 0.0)));
  // price above spot is impossible for a call
  EXPECT_TRUE(std::isnan(implied_vol(OptionType::Call, 150, 100, 100, 0.1, 0.0)));
  // below intrinsic
  EXPECT_TRUE(std::isnan(implied_vol(OptionType::Call, 1.0, 120, 100, 0.1, 0.0)));
  EXPECT_TRUE(std::isnan(implied_vol(OptionType::Call, 5, 100, 100, 0.0, 0.0)));
}

TEST(BlackScholes, YearsBetween) {
  EXPECT_NEAR(bs::years_between(0, 365 * 86400), 1.0, 1e-12);
  EXPECT_DOUBLE_EQ(bs::years_between(100, 50), 0.0);
}
