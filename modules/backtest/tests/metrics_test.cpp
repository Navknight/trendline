#include <gtest/gtest.h>

#include <cmath>

#include "trendline/backtest/metrics.hpp"

using namespace trendline::backtest;

static std::vector<EquityPoint> curve(std::initializer_list<double> eq) {
  std::vector<EquityPoint> c;
  long t = 0;
  for (double e : eq) c.push_back({t++, e});
  return c;
}

TEST(Metrics, TradeStatistics) {
  std::vector<TradeRecord> tr = {{"A", 0, 1, 100}, {"A", 2, 3, -50}, {"A", 4, 5, 50}, {"A", 6, 7, -25}};
  auto m = compute_metrics(tr, curve({1000, 1100, 1050, 1200, 900, 1000}), {}, 252, 1000);
  EXPECT_EQ(m.trades, 4);
  EXPECT_EQ(m.wins, 2);
  EXPECT_EQ(m.losses, 2);
  EXPECT_DOUBLE_EQ(m.win_rate, 0.5);
  EXPECT_DOUBLE_EQ(m.gross_profit, 150);
  EXPECT_DOUBLE_EQ(m.gross_loss, 75);
  EXPECT_DOUBLE_EQ(m.profit_factor, 2);
  EXPECT_DOUBLE_EQ(m.avg_win, 75);
  EXPECT_DOUBLE_EQ(m.avg_loss, 37.5);
  EXPECT_DOUBLE_EQ(m.total_pnl, 0);  // from the curve: 1000 - 1000
}

TEST(Metrics, MaxDrawdownHandComputed) {
  double pct = 0;
  // peak 1200 -> trough 900 = 300 (25%)
  EXPECT_DOUBLE_EQ(max_drawdown(curve({1000, 1100, 1050, 1200, 900, 1000}), &pct), 300);
  EXPECT_DOUBLE_EQ(pct, 0.25);
  EXPECT_DOUBLE_EQ(max_drawdown(curve({1, 2, 3}), &pct), 0);
  EXPECT_DOUBLE_EQ(pct, 0);
  EXPECT_DOUBLE_EQ(max_drawdown({}), 0);
  // earlier, smaller drawdown must not mask a later bigger one
  EXPECT_DOUBLE_EQ(max_drawdown(curve({100, 90, 100, 60})), 40);
}

TEST(Metrics, SharpeHandComputed) {
  // mean .02, sample sd sqrt(((.01)^2*2)/1) = .0141421; ratio 1.41421; * sqrt(4)
  EXPECT_NEAR(sharpe_ratio({0.01, 0.03}, 4), 2.8284271247, 1e-9);
  EXPECT_DOUBLE_EQ(sharpe_ratio({0.02, 0.02}, 252), 0);  // zero variance
  EXPECT_DOUBLE_EQ(sharpe_ratio({0.01}, 252), 0);
  EXPECT_DOUBLE_EQ(sharpe_ratio({}, 252), 0);
  EXPECT_NEAR(sharpe_ratio({0.01, -0.01, 0.01, -0.01}, 252), 0.0, 1e-12);
  EXPECT_LT(sharpe_ratio({-0.01, -0.03}, 4), 0);
}

TEST(Metrics, ReturnsFromCurve) {
  auto r = returns_from_curve(curve({100, 110, 99}));
  ASSERT_EQ(r.size(), 2u);
  EXPECT_NEAR(r[0], 0.10, 1e-12);
  EXPECT_NEAR(r[1], -0.10, 1e-12);
  EXPECT_TRUE(returns_from_curve(curve({100})).empty());
}

TEST(Metrics, ProfitFactorEdgeCases) {
  auto all_wins = compute_metrics({{"A", 0, 1, 10}}, {}, {}, 252, 0);
  EXPECT_TRUE(std::isinf(all_wins.profit_factor));
  EXPECT_DOUBLE_EQ(all_wins.win_rate, 1);
  EXPECT_DOUBLE_EQ(all_wins.total_pnl, 10);  // falls back to trade sum without a curve
  auto none = compute_metrics({}, {}, {}, 252, 0);
  EXPECT_DOUBLE_EQ(none.profit_factor, 0);
  EXPECT_DOUBLE_EQ(none.win_rate, 0);
  EXPECT_EQ(none.trades, 0);
  auto all_losses = compute_metrics({{"A", 0, 1, -10}}, {}, {}, 252, 0);
  EXPECT_DOUBLE_EQ(all_losses.profit_factor, 0);
}

TEST(Metrics, SharpeAndDrawdownFlowThroughComputeMetrics) {
  auto c = curve({1000, 1010, 1000});
  auto m = compute_metrics({}, c, returns_from_curve(c), 4, 1000);
  EXPECT_DOUBLE_EQ(m.max_drawdown, 10);
  EXPECT_NEAR(m.sharpe, sharpe_ratio(returns_from_curve(c), 4), 1e-15);
}
