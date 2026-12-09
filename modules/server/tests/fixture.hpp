#pragma once
#include <boost/json.hpp>
#include <gtest/gtest.h>

#include "trendline/paper_broker.hpp"
#include "trendline/server/api.hpp"
#include "trendline/server/demo_feed.hpp"

namespace tlsrv {
using namespace trendline;
using namespace trendline::server;
namespace json = boost::json;

struct Fixture {
  static PaperConfig zero_cost() {
    PaperConfig c;
    c.brokerage_per_order = 0;
    c.stt_sell_rate = 0;
    c.slippage_points = 0;
    return c;
  }
  Seconds now = 1'800'000'000;  // fixed "today"
  PaperBroker broker{zero_cost()};
  RiskGate gate;
  PnlTracker pnl{broker, gate};
  InMemoryEventLog log;
  OrderPipeline pipe{gate, broker, log};
  std::string token = "tok123";
  Api api;

  explicit Fixture(const std::string& cfg_path = "")
      : api(broker, gate, pipe, pnl, log, RiskConfig{}, make_opts(cfg_path)) {}

  Api::Options make_opts(const std::string& cfg_path) {
    Api::Options o;
    o.token = token;
    o.port = 8765;
    o.clock = [this] { return now; };
    o.config_path = cfg_path;
    o.instruments = demo_instruments();
    return o;
  }

  HttpRequest req(const std::string& method, const std::string& path, const std::string& body = "") const {
    HttpRequest r;
    r.method = method;
    r.target = path;
    r.host = "127.0.0.1:8765";
    r.authorization = "Bearer " + token;
    r.content_type = "application/json";
    r.body = body;
    return r;
  }
  json::value call(const std::string& method, const std::string& path, const std::string& body = "",
                   int* status = nullptr) {
    auto r = api.handle(req(method, path, body));
    if (status) *status = r.status;
    return json::parse(r.body);
  }
  void tick(std::int64_t tok, double px, Seconds t) {
    now = t;
    api.run_exclusive([&] { broker.feed_tick({tok, px, t}); });
  }
  static std::string order(int token, const char* side, int lots, double px) {
    return "{\"token\":" + std::to_string(token) + ",\"side\":\"" + side + "\",\"lots\":" + std::to_string(lots) +
           ",\"limit_price\":" + std::to_string(px) + "}";
  }
  // Reproduces the end-to-end scenario: +12,000 peak then back to +7,500 => cooldown.
  void make_locked() {
    tick(1, 100, now);
    call("POST", "/api/order", order(1, "BUY", 1, 100));
    tick(1, 260, now + 100);
    tick(1, 200, now + 60);
  }
};

}  // namespace tlsrv
