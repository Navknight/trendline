#pragma once
#include <map>
#include <string>
#include <vector>

#include "trendline/backtest/metrics.hpp"
#include "trendline/backtest/strategy.hpp"
#include "trendline/paper_broker.hpp"
#include "trendline/risk_gate.hpp"

namespace trendline::backtest {

// A RiskConfig under which no rule can ever trigger (for the "without guard" run).
RiskConfig disabled_risk_config();

struct BacktestConfig {
  std::string strategy = "ma_cross";
  Params params;
  PaperConfig paper;
  RiskConfig risk;
  bool use_risk_gate = true;     // false => disabled_risk_config() is used instead of `risk`
  int lot_size = 75;
  Seconds bar_seconds = 60;
  Seconds curve_interval = 60;   // equity curve sampling period (plus day open/close)
  Seconds tz_offset = 19800;     // trading-day boundary = local midnight (IST default)
  bool square_off_eod = true;    // flatten everything on each day's last tick
  double aggression = 0.01;      // aggressive-limit distance from the reference price
  double starting_equity = 500000;
};

struct RiskStats {
  int decisions = 0;            // orders submitted to the pipeline
  int blocked = 0;              // blocked by the gate
  int overrides_requested = 0;
  int overrides_used = 0;       // overrides that actually released a lock
  std::map<std::string, int> block_reasons;
};

struct BacktestResult {
  Metrics metrics;
  std::vector<EquityPoint> curve;
  std::vector<TradeRecord> trades;
  std::vector<double> daily_pnl;
  RiskStats risk;
  bool risk_gate_enabled = true;
  std::size_t ticks = 0;
  int days = 0;
  int fills = 0;
};

// Replays ticks (must be time-ordered) day by day. Each trading day gets a fresh
// broker, RiskGate, PnlTracker and strategy instance (the gate is a *daily*
// guard); equity carries over. Throws std::invalid_argument for an unknown strategy.
BacktestResult run_backtest(const std::vector<MarketTick>& ticks, const BacktestConfig& cfg,
                            const StrategyRegistry& registry);

struct GuardComparison {
  BacktestResult with_guard;
  BacktestResult without_guard;
  double pnl_saved = 0;       // with - without (positive: the guard helped)
  double drawdown_saved = 0;  // without.max_dd - with.max_dd
};
GuardComparison compare_guard(const std::vector<MarketTick>& ticks, BacktestConfig cfg,
                              const StrategyRegistry& registry);

}  // namespace trendline::backtest
