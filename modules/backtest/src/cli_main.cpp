// trendline_backtest_cli <csv|--synthetic> --strategy NAME [--param k=v ...]
//   --seed N --days N --symbols A,B --bar-seconds N --lot-size N --list --write-synthetic FILE
// CSV format: ts,symbol,price,volume (see trendline/backtest/data.hpp).
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>

#include "trendline/backtest/backtester.hpp"
#include "trendline/backtest/data.hpp"
#include "trendline/backtest/report.hpp"

using namespace trendline::backtest;

static void usage() {
  std::puts(
      "usage: trendline_backtest_cli <file.csv | --synthetic> --strategy NAME [options]\n"
      "  --param k=v        strategy parameter (repeatable)\n"
      "  --seed N           synthetic seed (default 42)\n"
      "  --days N           synthetic days (default 5)\n"
      "  --symbols A,B      synthetic symbols\n"
      "  --bar-seconds N    bar length (default 60)\n"
      "  --lot-size N       units per lot (default 75)\n"
      "  --write-synthetic F  write the synthetic data as CSV to F\n"
      "  --list             list strategies and their parameters\n"
      "CSV: ts,symbol,price,volume (unix seconds)");
}

int main(int argc, char** argv) {
  StrategyRegistry reg = StrategyRegistry::with_builtins();
  BacktestConfig cfg;
  SyntheticConfig syn;
  std::string csv, write_path;
  bool synthetic = false;

  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "missing value for %s\n", a.c_str());
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--synthetic") synthetic = true;
    else if (a == "--strategy") cfg.strategy = next();
    else if (a == "--param") {
      const std::string kv = next();
      const auto eq = kv.find('=');
      char* end = nullptr;
      const double v = eq == std::string::npos ? 0 : std::strtod(kv.c_str() + eq + 1, &end);
      if (eq == std::string::npos || end == kv.c_str() + eq + 1 || *end != '\0') {
        std::fprintf(stderr, "bad --param '%s' (expected k=v)\n", kv.c_str());
        return 2;
      }
      cfg.params[kv.substr(0, eq)] = v;
    } else if (a == "--seed") syn.seed = std::strtoull(next().c_str(), nullptr, 10);
    else if (a == "--days") syn.days = std::atoi(next().c_str());
    else if (a == "--symbols") {
      syn.symbols.clear();
      std::stringstream ss(next());
      std::string s;
      while (std::getline(ss, s, ',')) if (!s.empty()) syn.symbols.push_back(s);
    } else if (a == "--bar-seconds") cfg.bar_seconds = std::atoll(next().c_str());
    else if (a == "--lot-size") cfg.lot_size = std::atoi(next().c_str());
    else if (a == "--write-synthetic") write_path = next();
    else if (a == "--list") {
      for (const auto& s : reg.list()) {
        std::printf("%s - %s\n", s.name.c_str(), s.description.c_str());
        for (const auto& [k, v] : s.defaults) std::printf("    %-16s %g\n", k.c_str(), v);
      }
      return 0;
    } else if (a == "-h" || a == "--help") {
      usage();
      return 0;
    } else if (!a.empty() && a[0] != '-') csv = a;
    else {
      std::fprintf(stderr, "unknown option %s\n", a.c_str());
      usage();
      return 2;
    }
  }
  if (!synthetic && csv.empty()) {
    usage();
    return 2;
  }
  if (!reg.has(cfg.strategy)) {
    std::fprintf(stderr, "unknown strategy '%s' (try --list)\n", cfg.strategy.c_str());
    return 2;
  }
  for (const auto& info : reg.list())
    if (info.name == cfg.strategy)
      for (const auto& [k, v] : cfg.params)
        if (!info.defaults.count(k)) std::fprintf(stderr, "warning: unknown param '%s'\n", k.c_str());

  std::vector<MarketTick> ticks;
  if (synthetic) {
    ticks = generate_synthetic(syn);
    if (!write_path.empty()) {
      std::ofstream f(write_path);
      write_csv(f, ticks);
    }
  } else {
    LoadResult r = load_csv_file(csv);
    if (!r.ok()) {
      std::fprintf(stderr, "error: %s\n", r.error.c_str());
      return 1;
    }
    ticks = std::move(r.ticks);
  }
  if (ticks.empty()) {
    std::fprintf(stderr, "no ticks to replay\n");
    return 1;
  }

  std::printf("strategy=%s ticks=%zu%s\n\n", cfg.strategy.c_str(), ticks.size(),
              synthetic ? (" synthetic seed=" + std::to_string(syn.seed)).c_str() : "");
  GuardComparison c = compare_guard(ticks, cfg, reg);
  std::fputs(format_metrics_table(c.with_guard, "Metrics (risk guard ON)").c_str(), stdout);
  std::puts("");
  std::fputs(format_comparison(c).c_str(), stdout);
  return 0;
}
