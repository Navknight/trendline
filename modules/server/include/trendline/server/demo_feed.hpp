#pragma once
// Demo tick simulator: random-walks a few NIFTY option premiums into the PaperBroker.
#include <atomic>
#include <thread>
#include <vector>

#include "trendline/paper_broker.hpp"
#include "trendline/server/api.hpp"

namespace trendline::server {

std::vector<Instrument> demo_instruments();

class DemoFeed {
 public:
  DemoFeed(Api& api, PaperBroker& broker, std::vector<Instrument> instruments, unsigned seed = 7);
  ~DemoFeed() { stop(); }
  void start(int interval_ms = 1000);
  void stop();
  void step();  // one tick for every instrument (also used by tests)

 private:
  Api& api_;
  PaperBroker& broker_;
  std::vector<Instrument> inst_;
  std::vector<double> px_;
  unsigned long long rng_;
  std::atomic<bool> run_{false};
  std::thread th_;
};

}  // namespace trendline::server
