#include <gtest/gtest.h>

#include <cmath>
#include <sstream>

#include "trendline/backtest/backtester.hpp"
#include "trendline/backtest/data.hpp"
#include "trendline/backtest/report.hpp"

using namespace trendline;
using namespace trendline::backtest;

namespace {

// Buys one lot on the first tick of each strategy instance, never exits itself.
class BuyHold : public Strategy {
 public:
  std::string name() const override { return "buy_hold"; }
  void on_tick(StrategyContext& c, const MarketTick& t) override {
    if (!done_) {
      done_ = true;
      c.buy(t.symbol, 1, t.price, "bh");
    }
  }

 private:
  bool done_ = false;
};

// Alternates entry / exit on every tick.
class Churn : public Strategy {
 public:
  std::string name() const override { return "churn"; }
  void on_tick(StrategyContext& c, const MarketTick& t) override {
    if (c.position(t.symbol) == 0)
      c.buy(t.symbol, 1, t.price, "churn");
    else
      c.close(t.symbol, "churn");
  }
};

StrategyRegistry test_registry() {
  auto r = StrategyRegistry::with_builtins();
  r.add({"buy_hold", "test", {}}, [](const Params&) { return std::unique_ptr<Strategy>(new BuyHold); });
  r.add({"churn", "test", {}}, [](const Params&) { return std::unique_ptr<Strategy>(new Churn); });
  return r;
}

BacktestConfig free_cfg(const char* strat) {
  BacktestConfig c;
  c.strategy = strat;
  c.paper.brokerage_per_order = 0;
  c.paper.stt_sell_rate = 0;
  c.paper.slippage_points = 0;
  c.lot_size = 1;
  return c;
}

const Seconds kDay0 = 1736135100;  // 2025-01-06 09:15 IST

}  // namespace

TEST(Backtester, BuyHoldPnlTradesAndEquityCurve) {
  std::vector<MarketTick> t = {{kDay0, "X", 100, 1}, {kDay0 + 60, "X", 110, 1}, {kDay0 + 120, "X", 105, 1}};
  auto r = run_backtest(t, free_cfg("buy_hold"), test_registry());
  ASSERT_EQ(r.trades.size(), 1u);
  EXPECT_DOUBLE_EQ(r.trades[0].pnl, 5);  // bought 100, EOD square-off at 105
  EXPECT_DOUBLE_EQ(r.metrics.total_pnl, 5);
  EXPECT_EQ(r.metrics.trades, 1);
  EXPECT_DOUBLE_EQ(r.metrics.win_rate, 1);
  EXPECT_TRUE(std::isinf(r.metrics.profit_factor));
  EXPECT_EQ(r.days, 1);
  EXPECT_EQ(r.fills, 2);
  ASSERT_GE(r.curve.size(), 3u);
  EXPECT_DOUBLE_EQ(r.curve.front().equity, 500000);
  EXPECT_DOUBLE_EQ(r.curve[1].equity, 500010);  // marked at 110
  EXPECT_DOUBLE_EQ(r.curve.back().equity, 500005);
  EXPECT_DOUBLE_EQ(r.metrics.max_drawdown, 5);  // 500010 -> 500005
  ASSERT_EQ(r.daily_pnl.size(), 1u);
  EXPECT_DOUBLE_EQ(r.daily_pnl[0], 5);
}

TEST(Backtester, CostsReduceTradePnl) {
  std::vector<MarketTick> t = {{kDay0, "X", 100, 1}, {kDay0 + 60, "X", 110, 1}};
  auto cfg = free_cfg("buy_hold");
  cfg.paper.brokerage_per_order = 3;  // two orders
  auto r = run_backtest(t, cfg, test_registry());
  EXPECT_DOUBLE_EQ(r.trades[0].pnl, 10 - 6);
  EXPECT_DOUBLE_EQ(r.metrics.total_pnl, 4);
}

TEST(Backtester, EachTradingDayGetsAFreshSessionAndEquityCarries) {
  std::vector<MarketTick> t = {{kDay0, "X", 100, 1},           {kDay0 + 60, "X", 110, 1},
                               {kDay0 + 86400, "X", 200, 1},   {kDay0 + 86460, "X", 190, 1}};
  auto r = run_backtest(t, free_cfg("buy_hold"), test_registry());
  EXPECT_EQ(r.days, 2);
  ASSERT_EQ(r.trades.size(), 2u);
  EXPECT_DOUBLE_EQ(r.trades[0].pnl, 10);
  EXPECT_DOUBLE_EQ(r.trades[1].pnl, -10);
  EXPECT_DOUBLE_EQ(r.metrics.total_pnl, 0);
  EXPECT_DOUBLE_EQ(r.curve.back().equity, 500000);
  ASSERT_EQ(r.daily_pnl.size(), 2u);
  EXPECT_DOUBLE_EQ(r.daily_pnl[1], -10);
  EXPECT_NE(r.metrics.sharpe, 0);  // daily returns used with 2 days
}

TEST(Backtester, WithoutSquareOffPositionStaysOpenAndIsMarked) {
  std::vector<MarketTick> t = {{kDay0, "X", 100, 1}, {kDay0 + 60, "X", 110, 1}};
  auto cfg = free_cfg("buy_hold");
  cfg.square_off_eod = false;
  auto r = run_backtest(t, cfg, test_registry());
  EXPECT_TRUE(r.trades.empty());
  EXPECT_DOUBLE_EQ(r.metrics.total_pnl, 10);
}

TEST(Backtester, UnknownStrategyThrows) {
  auto cfg = free_cfg("nope");
  EXPECT_THROW(run_backtest({{kDay0, "X", 1, 1}}, cfg, test_registry()), std::invalid_argument);
}

TEST(Backtester, EmptyInputIsHarmless) {
  auto r = run_backtest({}, free_cfg("buy_hold"), test_registry());
  EXPECT_EQ(r.ticks, 0u);
  EXPECT_EQ(r.metrics.trades, 0);
  EXPECT_DOUBLE_EQ(r.metrics.total_pnl, 0);
}

TEST(Backtester, GateBlocksEntriesPastTradeLimitButNotExits) {
  std::vector<MarketTick> t;
  for (int i = 0; i < 10; ++i) t.push_back({kDay0 + i, "X", 100, 1});  // flat price: zero pnl
  auto cfg = free_cfg("churn");
  cfg.risk.max_trades_per_day = 2;
  auto guarded = run_backtest(t, cfg, test_registry());
  EXPECT_EQ(guarded.metrics.trades, 2);
  EXPECT_GT(guarded.risk.blocked, 0);
  EXPECT_EQ(guarded.risk.block_reasons.at("Max trades per day reached"), guarded.risk.blocked);
  EXPECT_TRUE(guarded.risk_gate_enabled);

  cfg.use_risk_gate = false;
  auto open = run_backtest(t, cfg, test_registry());
  EXPECT_EQ(open.metrics.trades, 5);
  EXPECT_EQ(open.risk.blocked, 0);
  EXPECT_FALSE(open.risk_gate_enabled);
}

TEST(Backtester, DisabledRiskConfigNeverTriggers) {
  RiskGate g(disabled_risk_config());
  g.on_pnl(-1e9, 0);
  g.on_pnl(1e9, 1);
  g.on_pnl(-1e9, 2);
  OrderIntent in;
  EXPECT_TRUE(g.check(in, 3).allowed);
  for (int i = 0; i < 1000; ++i) g.on_trade_opened();
  g.on_trade_closed(-5, 4);
  EXPECT_TRUE(g.check(in, 4).allowed);
}

TEST(Backtester, GateBlocksEntriesAfterMaxDailyLoss) {
  // Price collapses; buy_hold is stuck long, then churn-like re-entry is blocked.
  struct Revenge : Strategy {
    std::string name() const override { return "revenge"; }
    void on_tick(StrategyContext& c, const MarketTick& t) override {
      if (c.position(t.symbol) == 0) c.buy(t.symbol, 1, t.price, "r");
      else if (t.price < 60) c.close(t.symbol, "r");
    }
  };
  auto reg = test_registry();
  reg.add({"revenge", "t", {}}, [](const Params&) { return std::unique_ptr<Strategy>(new Revenge); });
  std::vector<MarketTick> t;
  for (int i = 0; i < 50; ++i) t.push_back({kDay0 + i * 10, "X", 100.0 - i * 2, 1});  // 100 -> 2
  auto cfg = free_cfg("revenge");
  cfg.lot_size = 10;
  cfg.risk.max_daily_loss = 300;
  cfg.risk.reentry_after_loss_seconds = 0;
  auto c = compare_guard(t, cfg, reg);
  EXPECT_GT(c.with_guard.risk.blocked, 0);
  EXPECT_GT(c.pnl_saved, 0);
  EXPECT_GT(c.with_guard.metrics.total_pnl, c.without_guard.metrics.total_pnl);
}

TEST(Backtester, OverrideCountersAreReported) {
  struct Pleader : Strategy {
    std::string name() const override { return "pleader"; }
    void on_tick(StrategyContext& c, const MarketTick& t) override {
      if (c.position(t.symbol) == 0) {
        if (!c.buy(t.symbol, 1, t.price, "p").allowed) c.request_override("please");
      } else {
        c.close(t.symbol, "p");
      }
    }
  };
  auto reg = test_registry();
  reg.add({"pleader", "t", {}}, [](const Params&) { return std::unique_ptr<Strategy>(new Pleader); });
  std::vector<MarketTick> t;
  for (int i = 0; i < 400; ++i) t.push_back({kDay0 + i, "X", 100, 1});
  auto cfg = free_cfg("pleader");
  cfg.risk.max_trades_per_day = 1;
  cfg.risk.cooldown_seconds = 0;
  auto r = run_backtest(t, cfg, reg);
  EXPECT_GT(r.risk.overrides_requested, 0);
  EXPECT_GE(r.risk.blocked, 1);
}

TEST(Backtester, OrdersAreLimitAggressiveAndAlwaysFill) {
  // If limits were not marketable the position would never open.
  std::vector<MarketTick> t = {{kDay0, "X", 100.03, 1}, {kDay0 + 1, "X", 100.03, 1}};
  auto r = run_backtest(t, free_cfg("buy_hold"), test_registry());
  EXPECT_EQ(r.fills, 2);
}

TEST(Backtester, CsvEndToEnd) {
  std::ostringstream os;
  os << "ts,symbol,price,volume\n";
  for (int i = 0; i < 120; ++i) os << kDay0 + i * 60 << ",OPT," << (100 + (i % 20) - (i % 7)) << ",10\n";
  std::istringstream is(os.str());
  auto l = load_csv(is);
  ASSERT_TRUE(l.ok());
  auto cfg = BacktestConfig{};
  cfg.strategy = "ma_cross";
  auto r = run_backtest(l.ticks, cfg, test_registry());
  EXPECT_EQ(r.ticks, 120u);
  EXPECT_GT(r.metrics.trades, 0);
}

TEST(Backtester, DeterministicAcrossRunsForEveryBuiltin) {
  SyntheticConfig sc;
  sc.days = 3;
  auto ticks = generate_synthetic(sc);
  auto reg = StrategyRegistry::with_builtins();
  for (const auto& info : reg.list()) {
    BacktestConfig cfg;
    cfg.strategy = info.name;
    auto a = run_backtest(ticks, cfg, reg), b = run_backtest(ticks, cfg, reg);
    EXPECT_EQ(a.metrics.total_pnl, b.metrics.total_pnl) << info.name;
    EXPECT_EQ(a.metrics.sharpe, b.metrics.sharpe) << info.name;
    EXPECT_EQ(a.trades.size(), b.trades.size()) << info.name;
    ASSERT_EQ(a.curve.size(), b.curve.size()) << info.name;
    for (std::size_t i = 0; i < a.curve.size(); ++i) ASSERT_EQ(a.curve[i].equity, b.curve[i].equity);
    EXPECT_EQ(a.risk.blocked, b.risk.blocked) << info.name;
  }
}

TEST(Backtester, MetricsAreInternallyConsistentOnSyntheticData) {
  SyntheticConfig sc;
  sc.days = 4;
  auto ticks = generate_synthetic(sc);
  BacktestConfig cfg;
  cfg.strategy = "ma_cross";
  cfg.params = {{"fast", 3}, {"slow", 8}};
  auto r = run_backtest(ticks, cfg, StrategyRegistry::with_builtins());
  double sum = 0;
  for (const auto& t : r.trades) sum += t.pnl;
  EXPECT_EQ(r.days, 4);
  EXPECT_EQ(r.metrics.trades, static_cast<int>(r.trades.size()));
  EXPECT_LE(r.metrics.wins + r.metrics.losses, r.metrics.trades);
  EXPECT_NEAR(sum, r.metrics.total_pnl, 1e-6);  // everything is squared off each day
  EXPECT_GE(r.metrics.max_drawdown, 0);
  for (std::size_t i = 1; i < r.curve.size(); ++i) ASSERT_GE(r.curve[i].time, r.curve[i - 1].time);
}

TEST(Backtester, GuardSavesMoneyForTheSimulatedDiscretionaryTrader) {
  SyntheticConfig sc;  // seed 42, 5 days
  auto ticks = generate_synthetic(sc);
  BacktestConfig cfg;
  cfg.strategy = "discretionary";
  auto c = compare_guard(ticks, cfg, StrategyRegistry::with_builtins());
  EXPECT_TRUE(c.with_guard.risk_gate_enabled);
  EXPECT_FALSE(c.without_guard.risk_gate_enabled);
  EXPECT_GT(c.with_guard.risk.blocked, 0);
  EXPECT_LT(c.with_guard.metrics.trades, c.without_guard.metrics.trades);
  EXPECT_GT(c.pnl_saved, 0);
  EXPECT_GT(c.drawdown_saved, 0);
  EXPECT_DOUBLE_EQ(c.pnl_saved, c.with_guard.metrics.total_pnl - c.without_guard.metrics.total_pnl);
}

TEST(Report, TablesMentionTheKeyFigures) {
  SyntheticConfig sc;
  sc.days = 2;
  BacktestConfig cfg;
  cfg.strategy = "discretionary";
  auto c = compare_guard(generate_synthetic(sc), cfg, StrategyRegistry::with_builtins());
  auto a = format_metrics_table(c.with_guard, "T");
  EXPECT_NE(a.find("Total P&L"), std::string::npos);
  EXPECT_NE(a.find("Profit factor"), std::string::npos);
  EXPECT_NE(a.find("Sharpe"), std::string::npos);
  auto b = format_comparison(c);
  EXPECT_NE(b.find("WITH guard"), std::string::npos);
  EXPECT_NE(b.find("WITHOUT guard"), std::string::npos);
  EXPECT_NE(b.find("P&L saved"), std::string::npos);
}
