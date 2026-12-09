#include "trendline/backtest/metrics.hpp"

#include <cmath>
#include <limits>

namespace trendline::backtest {

std::vector<double> returns_from_curve(const std::vector<EquityPoint>& c) {
  std::vector<double> r;
  for (std::size_t i = 1; i < c.size(); ++i)
    r.push_back(c[i - 1].equity != 0 ? c[i].equity / c[i - 1].equity - 1.0 : 0.0);
  return r;
}

double sharpe_ratio(const std::vector<double>& r, double ppy) {
  if (r.size() < 2) return 0;
  double mean = 0;
  for (double x : r) mean += x;
  mean /= static_cast<double>(r.size());
  double ss = 0;
  for (double x : r) ss += (x - mean) * (x - mean);
  const double sd = std::sqrt(ss / static_cast<double>(r.size() - 1));
  if (sd < 1e-15) return 0;
  return mean / sd * std::sqrt(ppy);
}

double max_drawdown(const std::vector<EquityPoint>& c, double* pct) {
  double peak = 0, dd = 0, ddpct = 0;
  bool first = true;
  for (const auto& p : c) {
    if (first || p.equity > peak) peak = p.equity;
    first = false;
    const double d = peak - p.equity;
    if (d > dd) dd = d;
    if (peak > 0 && d / peak > ddpct) ddpct = d / peak;
  }
  if (pct) *pct = ddpct;
  return dd;
}

Metrics compute_metrics(const std::vector<TradeRecord>& trades, const std::vector<EquityPoint>& curve,
                        const std::vector<double>& returns, double ppy, double start_equity) {
  Metrics m;
  double sum = 0;
  for (const auto& t : trades) {
    ++m.trades;
    sum += t.pnl;
    if (t.pnl > 0) {
      ++m.wins;
      m.gross_profit += t.pnl;
    } else if (t.pnl < 0) {
      ++m.losses;
      m.gross_loss += -t.pnl;
    }
  }
  m.total_pnl = curve.empty() ? sum : curve.back().equity - start_equity;
  if (m.trades > 0) m.win_rate = static_cast<double>(m.wins) / m.trades;
  if (m.gross_loss > 0)
    m.profit_factor = m.gross_profit / m.gross_loss;
  else
    m.profit_factor = m.gross_profit > 0 ? std::numeric_limits<double>::infinity() : 0.0;
  if (m.wins) m.avg_win = m.gross_profit / m.wins;
  if (m.losses) m.avg_loss = m.gross_loss / m.losses;
  m.max_drawdown = max_drawdown(curve, &m.max_drawdown_pct);
  m.sharpe = sharpe_ratio(returns, ppy);
  return m;
}

}  // namespace trendline::backtest
