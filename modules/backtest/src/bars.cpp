#include "trendline/backtest/bars.hpp"

#include <algorithm>

namespace trendline::backtest {

Seconds BarAggregator::bucket_start(Seconds t, Seconds len) {
  Seconds q = t / len;
  if (t % len != 0 && t < 0) --q;  // floor division for negative times
  return q * len;
}

std::optional<Bar> BarAggregator::on_tick(const MarketTick& t) {
  const Seconds b = bucket_start(t.time, len_);
  auto it = cur_.find(t.symbol);
  std::optional<Bar> done;
  if (it != cur_.end() && it->second.start != b) {
    done = it->second;
    cur_.erase(it);
    it = cur_.end();
  }
  if (it == cur_.end()) {
    Bar nb;
    nb.symbol = t.symbol;
    nb.start = b;
    nb.length = len_;
    nb.open = nb.high = nb.low = nb.close = t.price;
    nb.volume = t.volume;
    nb.ticks = 1;
    cur_.emplace(t.symbol, nb);
  } else {
    Bar& bar = it->second;
    bar.high = std::max(bar.high, t.price);
    bar.low = std::min(bar.low, t.price);
    bar.close = t.price;
    bar.volume += t.volume;
    ++bar.ticks;
  }
  return done;
}

std::vector<Bar> BarAggregator::flush() {
  std::vector<Bar> out;
  for (auto& [sym, bar] : cur_) out.push_back(bar);
  cur_.clear();
  return out;
}

const Bar* BarAggregator::current(const std::string& symbol) const {
  auto it = cur_.find(symbol);
  return it == cur_.end() ? nullptr : &it->second;
}

}  // namespace trendline::backtest
