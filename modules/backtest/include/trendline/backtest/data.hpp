#pragma once
#include <cstdint>
#include <iosfwd>
#include <string>
#include <vector>

#include "trendline/backtest/bars.hpp"

namespace trendline::backtest {

// CSV format (ticks or candles; one row per print, candles use the close):
//
//     ts,symbol,price,volume
//     1736135100,NIFTY24500CE,101.25,150
//
// ts      integer unix seconds (UTC); a fractional part is truncated
// symbol  instrument name, any text without a comma
// price   last traded price (> 0)
// volume  traded quantity for the print / candle (optional column, default 0)
//
// A first line whose ts is not a number is treated as a header. Blank lines and
// lines starting with '#' are ignored. Rows are stably sorted by ts if needed.
struct LoadResult {
  std::vector<MarketTick> ticks;
  std::string error;  // empty on success, otherwise "line N: ..."
  bool ok() const { return error.empty(); }
};
LoadResult load_csv(std::istream& in);
LoadResult load_csv_file(const std::string& path);
void write_csv(std::ostream& out, const std::vector<MarketTick>& ticks);

// Deterministic synthetic market (seeded std::mt19937_64 + hand-rolled
// distributions, so output is identical across platforms/compilers).
// Price follows regime-switching drift (up / down / chop) with noise;
// volume spikes with large moves.
struct SyntheticConfig {
  std::uint64_t seed = 42;
  int days = 5;
  std::vector<std::string> symbols = {"NIFTY24500CE"};
  Seconds start_ts = 1736135100;  // 2025-01-06 09:15 IST
  Seconds session_seconds = 22500;  // 6h15m
  Seconds tick_seconds = 5;
  double start_price = 120;
  double sigma = 0.0012;  // per-tick log-return stdev
};
std::vector<MarketTick> generate_synthetic(const SyntheticConfig& cfg);

}  // namespace trendline::backtest
