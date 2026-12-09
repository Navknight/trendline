#pragma once
#include <string>
#include <vector>

#include "trendline/types.hpp"

namespace trendline::backtest {

struct EquityPoint {
  Seconds time = 0;
  double equity = 0;
};

// A round trip: from flat to flat, net of all costs.
struct TradeRecord {
  std::string symbol;
  Seconds open_time = 0;
  Seconds close_time = 0;
  double pnl = 0;
};

struct Metrics {
  double total_pnl = 0;
  int trades = 0;
  int wins = 0;
  int losses = 0;
  double win_rate = 0;       // wins / trades, 0 if no trades
  double gross_profit = 0;
  double gross_loss = 0;     // positive magnitude
  double profit_factor = 0;  // gross_profit / gross_loss; inf if no losses but profit; 0 if neither
  double avg_win = 0;
  double avg_loss = 0;       // positive magnitude
  double max_drawdown = 0;     // largest peak-to-trough equity drop, currency
  double max_drawdown_pct = 0; // same, as a fraction of the peak equity
  double sharpe = 0;           // annualised, risk-free rate 0
};

// Simple returns between consecutive curve points: e[i]/e[i-1] - 1.
std::vector<double> returns_from_curve(const std::vector<EquityPoint>& curve);
// mean/stdev (sample, n-1) * sqrt(periods_per_year); 0 if < 2 returns or zero variance.
double sharpe_ratio(const std::vector<double>& returns, double periods_per_year);
double max_drawdown(const std::vector<EquityPoint>& curve, double* pct = nullptr);

// total_pnl = last equity - starting_equity (falls back to the sum of trades
// when the curve is empty). `returns` feeds Sharpe.
Metrics compute_metrics(const std::vector<TradeRecord>& trades,
                        const std::vector<EquityPoint>& curve,
                        const std::vector<double>& returns, double periods_per_year,
                        double starting_equity);

}  // namespace trendline::backtest
