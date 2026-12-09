#include "trendline/backtest/strategy.hpp"

#include <algorithm>
#include <cmath>

namespace trendline::backtest {

double param(const Params& p, const std::string& key, double fallback) {
  auto it = p.find(key);
  return it == p.end() ? fallback : it->second;
}

double aggressive_limit(Side side, double ref, double aggression, double tick) {
  if (tick <= 0) tick = 0.05;
  if (side == Side::Buy) {
    const double raw = ref * (1.0 + aggression);
    return std::ceil(raw / tick - 1e-9) * tick;
  }
  const double raw = ref * (1.0 - aggression);
  return std::max(tick, std::floor(raw / tick + 1e-9) * tick);
}

void StrategyRegistry::add(StrategyInfo info, Factory f) {
  const std::string name = info.name;
  entries_[name] = Entry{std::move(info), std::move(f)};
}

std::unique_ptr<Strategy> StrategyRegistry::create(const std::string& name,
                                                   const Params& overrides) const {
  auto it = entries_.find(name);
  if (it == entries_.end()) return nullptr;
  Params merged = it->second.info.defaults;
  for (const auto& [k, v] : overrides) merged[k] = v;
  return it->second.factory(merged);
}

std::vector<StrategyInfo> StrategyRegistry::list() const {
  std::vector<StrategyInfo> v;
  for (const auto& [n, e] : entries_) v.push_back(e.info);
  return v;
}

}  // namespace trendline::backtest
