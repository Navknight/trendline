#include "trendline/backtest/report.hpp"

#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace trendline::backtest {
namespace {
std::string fmt(const char* f, ...) {
  char buf[512];
  va_list ap;
  va_start(ap, f);
  std::vsnprintf(buf, sizeof buf, f, ap);
  va_end(ap);
  return buf;
}
std::string pf(double v) { return std::isinf(v) ? std::string("inf") : fmt("%.2f", v); }
}  // namespace

std::string format_metrics_table(const BacktestResult& r, const std::string& title) {
  const Metrics& m = r.metrics;
  std::string s = fmt("== %s ==\n", title.c_str());
  s += fmt("  %-18s %14.2f\n", "Total P&L", m.total_pnl);
  s += fmt("  %-18s %14d\n", "Trades", m.trades);
  s += fmt("  %-18s %13.1f%%\n", "Win rate", m.win_rate * 100);
  s += fmt("  %-18s %14s\n", "Profit factor", pf(m.profit_factor).c_str());
  s += fmt("  %-18s %14.2f\n", "Avg win", m.avg_win);
  s += fmt("  %-18s %14.2f\n", "Avg loss", m.avg_loss);
  s += fmt("  %-18s %9.2f (%.1f%%)\n", "Max drawdown", m.max_drawdown, m.max_drawdown_pct * 100);
  s += fmt("  %-18s %14.2f\n", "Sharpe", m.sharpe);
  s += fmt("  %-18s %14d\n", "Days", r.days);
  s += fmt("  %-18s %14zu\n", "Ticks", r.ticks);
  if (r.risk_gate_enabled) {
    s += fmt("  %-18s %14d / %d\n", "Blocked / orders", r.risk.blocked, r.risk.decisions);
    s += fmt("  %-18s %14d / %d\n", "Overrides used/req", r.risk.overrides_used,
             r.risk.overrides_requested);
    for (const auto& [reason, n] : r.risk.block_reasons)
      s += fmt("    blocked x%-4d %s\n", n, reason.substr(0, 60).c_str());
  }
  return s;
}

std::string format_comparison(const GuardComparison& c) {
  const Metrics &a = c.with_guard.metrics, &b = c.without_guard.metrics;
  std::string s = "== Risk guard comparison ==\n";
  s += fmt("  %-16s %14s %14s\n", "", "WITH guard", "WITHOUT guard");
  s += fmt("  %-16s %14.2f %14.2f\n", "Total P&L", a.total_pnl, b.total_pnl);
  s += fmt("  %-16s %14d %14d\n", "Trades", a.trades, b.trades);
  s += fmt("  %-16s %13.1f%% %13.1f%%\n", "Win rate", a.win_rate * 100, b.win_rate * 100);
  s += fmt("  %-16s %14s %14s\n", "Profit factor", pf(a.profit_factor).c_str(),
           pf(b.profit_factor).c_str());
  s += fmt("  %-16s %14.2f %14.2f\n", "Max drawdown", a.max_drawdown, b.max_drawdown);
  s += fmt("  %-16s %14.2f %14.2f\n", "Sharpe", a.sharpe, b.sharpe);
  s += fmt("  Guard: %d blocks, %d overrides used (%d requested)\n", c.with_guard.risk.blocked,
           c.with_guard.risk.overrides_used, c.with_guard.risk.overrides_requested);
  s += fmt("  P&L saved by guard: %+.2f   drawdown reduced by: %+.2f\n", c.pnl_saved,
           c.drawdown_saved);
  return s;
}

}  // namespace trendline::backtest
