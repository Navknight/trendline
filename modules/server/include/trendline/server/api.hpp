#pragma once
// Transport-independent request handlers. Everything here can be called without
// sockets (tests do exactly that). Depends only on IBroker + the risk engine.
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "trendline/broker.hpp"
#include "trendline/event_log.hpp"
#include "trendline/order_pipeline.hpp"
#include "trendline/pnl_tracker.hpp"
#include "trendline/risk_gate.hpp"

namespace trendline::server {

struct HttpRequest {
  std::string method;  // "GET", "POST", "PUT"
  std::string target;  // path[?query]
  std::string host;    // Host header
  std::string origin;  // Origin header ("" if absent)
  std::string authorization;  // "Bearer <token>"
  std::string content_type;
  std::string body;
};

struct HttpResponse {
  int status = 200;
  std::string content_type = "application/json";
  std::string body;
};

using Clock = std::function<Seconds()>;
Seconds wall_clock_seconds();
std::string random_token();

// Validation bounds for RiskConfig (also sent to the UI so forms match).
struct Bound {
  const char* key;
  double min, max, step;
};
const std::vector<Bound>& config_bounds();
std::string config_to_json(const RiskConfig& c);
// Merges a (partial) JSON object onto `base`. Returns "" on success, else a plain-language error.
std::string parse_config(const std::string& json, RiskConfig& base);
bool load_config_file(const std::string& path, RiskConfig& out);

class Api {
 public:
  struct Options {
    std::string token;            // required bearer token
    int port = 0;                 // port the server is bound to (Host header check)
    Clock clock = wall_clock_seconds;
    std::string config_path;      // where PUT /api/config persists ("" = don't persist)
    std::vector<Instrument> instruments;  // tradable contracts offered by the order ticket
    bool demo = false;
    int max_lots = 50;
  };

  Api(IBroker& broker, RiskGate& gate, OrderPipeline& pipeline, PnlTracker& pnl,
      const InMemoryEventLog& log, RiskConfig active_config, Options opt);

  const Clock& state_clock() const { return opt_.clock; }
  void set_port(int p) { port_ = p; }
  // Called (without the internal lock held) after anything that changes state.
  void set_notifier(std::function<void()> n) { notify_ = std::move(n); }

  // Run `fn` (e.g. feeding a tick into the broker) under the API lock, then refresh and notify.
  void run_exclusive(const std::function<void()>& fn);

  // --- security (used by the transport for static files and WebSocket upgrades too) ---
  bool host_ok(std::string_view host) const;
  bool origin_ok(std::string_view origin) const;  // empty origin is fine (non-browser / same-origin GET)
  bool token_ok(std::string_view token) const;

  HttpResponse handle(const HttpRequest& req);
  std::string state_json();

 private:
  struct FillRec {
    Seconds time;
    std::string symbol, side;
    int qty;
    double price, costs, realised;
  };

  void refresh(Seconds now);  // lock-transition tracking; caller holds mu_
  std::string state_locked(Seconds now);
  HttpResponse get_order_ticket_info();
  HttpResponse post_order(const std::string& body);
  HttpResponse post_flatten();
  HttpResponse post_override(const std::string& body);
  HttpResponse get_override();
  HttpResponse get_config();
  HttpResponse put_config(const std::string& body);
  HttpResponse get_journal();
  std::string override_json(Seconds now);
  bool config_can_apply_now(Seconds now) const;

  IBroker& broker_;
  RiskGate& gate_;
  OrderPipeline& pipe_;
  PnlTracker& pnl_;
  const InMemoryEventLog& log_;
  Options opt_;
  int port_;
  RiskConfig active_, saved_;
  bool pending_ = false;
  std::function<void()> notify_;

  mutable std::recursive_mutex mu_;
  // Mirrors of state the RiskGate does not expose.
  bool was_locked_ = false;
  Seconds locked_since_ = 0, locked_until_ = 0, override_ready_at_ = -1;
  double peak_at_lock_ = 0, pnl_at_lock_ = 0;
  std::string lock_kind_, lock_reason_;
  int trades_today_ = 0;
  double day_peak_ = 0;
  std::map<std::int64_t, double> ltp_;
  std::vector<FillRec> fills_;
};

}  // namespace trendline::server
