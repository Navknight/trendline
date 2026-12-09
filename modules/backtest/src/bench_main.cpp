// Replay throughput micro-benchmark: ticks/second through
// Strategy -> OrderPipeline -> PaperBroker. Wall time here is measurement only;
// the replay itself never reads a clock.
#include <chrono>
#include <cstdio>
#include <cstdlib>

#include "trendline/backtest/backtester.hpp"
#include "trendline/backtest/data.hpp"

using namespace trendline::backtest;

int main(int argc, char** argv) {
  SyntheticConfig syn;
  syn.days = argc > 1 ? std::atoi(argv[1]) : 20;
  syn.tick_seconds = 1;
  syn.symbols = {"BENCHCE", "BENCHPE"};
  const auto ticks = generate_synthetic(syn);
  std::printf("generated %zu ticks (%d days, 2 symbols)\n", ticks.size(), syn.days);

  StrategyRegistry reg = StrategyRegistry::with_builtins();
  for (const char* strat : {"ma_cross", "trendline_breakout", "discretionary"}) {
    for (bool guard : {true, false}) {
      BacktestConfig cfg;
      cfg.strategy = strat;
      cfg.use_risk_gate = guard;
      const auto t0 = std::chrono::steady_clock::now();
      const BacktestResult r = run_backtest(ticks, cfg, reg);
      const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      std::printf("%-20s guard=%-3s %9.0f ticks/s  (%.3fs, %d fills, pnl %.0f)\n", strat,
                  guard ? "on" : "off", static_cast<double>(ticks.size()) / s, s, r.fills,
                  r.metrics.total_pnl);
    }
  }
  return 0;
}
