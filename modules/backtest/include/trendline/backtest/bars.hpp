#pragma once
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "trendline/types.hpp"

namespace trendline::backtest {

// One market data print. Candle files are replayed as ticks (price = close).
struct MarketTick {
  Seconds time = 0;
  std::string symbol;
  double price = 0;
  double volume = 0;
};

struct Bar {
  std::string symbol;
  Seconds start = 0;  // bucket start (unix seconds, aligned to bar length)
  Seconds length = 0;
  double open = 0, high = 0, low = 0, close = 0;
  double volume = 0;
  int ticks = 0;
};

// Aggregates ticks into fixed-length OHLCV bars, per symbol. Time comes only
// from the ticks (nothing reads a clock). A bar is emitted when the first tick
// of a later bucket arrives; buckets with no ticks produce no bar.
class BarAggregator {
 public:
  explicit BarAggregator(Seconds bar_seconds) : len_(bar_seconds > 0 ? bar_seconds : 60) {}

  // Returns the just-completed bar of tick.symbol, if this tick opened a new bucket.
  std::optional<Bar> on_tick(const MarketTick& t);
  // Emits all partially built bars (ordered by symbol) and clears state.
  std::vector<Bar> flush();
  const Bar* current(const std::string& symbol) const;
  Seconds bar_seconds() const { return len_; }

  static Seconds bucket_start(Seconds t, Seconds len);

 private:
  Seconds len_;
  std::map<std::string, Bar> cur_;
};

}  // namespace trendline::backtest
