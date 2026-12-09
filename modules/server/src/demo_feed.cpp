#include "trendline/server/demo_feed.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace trendline::server {

std::vector<Instrument> demo_instruments() {
  auto mk = [](const char* s, std::int64_t tok, double strike, OptionType t) {
    return Instrument{s, tok, 75, 0, strike, t};
  };
  return {mk("NIFTY 24500 CE", 1, 24500, OptionType::Call), mk("NIFTY 24600 CE", 2, 24600, OptionType::Call),
          mk("NIFTY 24500 PE", 3, 24500, OptionType::Put), mk("NIFTY 24400 PE", 4, 24400, OptionType::Put)};
}

DemoFeed::DemoFeed(Api& api, PaperBroker& broker, std::vector<Instrument> inst, unsigned seed)
    : api_(api), broker_(broker), inst_(std::move(inst)), rng_(seed * 2654435761ULL + 1) {
  const double start[] = {120, 70, 110, 65};
  for (size_t i = 0; i < inst_.size(); ++i) px_.push_back(start[i % 4]);
}

void DemoFeed::step() {
  api_.run_exclusive([this] {
    const Seconds now = api_.state_clock()();
    for (size_t i = 0; i < inst_.size(); ++i) {
      rng_ = rng_ * 6364136223846793005ULL + 1442695040888963407ULL;
      const double u = static_cast<double>((rng_ >> 33) & 0xFFFF) / 65535.0 - 0.5;  // -0.5..0.5
      px_[i] = std::max(1.0, px_[i] * (1.0 + u * 0.03));
      broker_.feed_tick({inst_[i].token, std::round(px_[i] / 0.05) * 0.05, now});
    }
  });
}

void DemoFeed::start(int interval_ms) {
  if (run_.exchange(true)) return;
  th_ = std::thread([this, interval_ms] {
    while (run_) {
      step();
      std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms));
    }
  });
}

void DemoFeed::stop() {
  run_ = false;
  if (th_.joinable()) th_.join();
}

}  // namespace trendline::server
