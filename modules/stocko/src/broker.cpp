#include "trendline/stocko/broker.hpp"

#include <algorithm>
#include <chrono>
#include <thread>

#include "trendline/stocko/feed.hpp"

namespace trendline::stocko {

Clocks Clocks::real() {
  Clocks c;
  c.mono = [] {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
  };
  c.wall = [] {
    using namespace std::chrono;
    return static_cast<Seconds>(duration_cast<seconds>(system_clock::now().time_since_epoch()).count());
  };
  c.sleep = [](double s) { std::this_thread::sleep_for(std::chrono::duration<double>(s)); };
  return c;
}

StockoBroker::StockoBroker(StockoConfig cfg, IHttpClient& http, Clocks clocks,
                           std::shared_ptr<const InstrumentIndex> instruments)
    : cfg_(std::move(cfg)),
      http_(http),
      clk_(std::move(clocks)),
      instruments_(std::move(instruments)),
      limiter_(cfg_.order_rate_per_sec, cfg_.order_rate_per_sec),
      next_user_order_id_(cfg_.user_order_id_start) {
  if (!cfg_.access_token.empty()) tokens_.set(cfg_.access_token, clk_.wall());
}

void StockoBroker::set_error(const std::string& e) const {
  std::lock_guard<std::mutex> lk(mu_);
  err_ = e;
}
std::string StockoBroker::last_error() const {
  std::lock_guard<std::mutex> lk(mu_);
  return err_;
}

bool StockoBroker::needs_login(Seconds now) const {
  std::lock_guard<std::mutex> lk(mu_);
  return tokens_.needs_login(now);
}

void StockoBroker::set_access_token(const std::string& token, Seconds issued_at, long long expires_in) {
  std::lock_guard<std::mutex> lk(mu_);
  tokens_.set(token, issued_at, expires_in);
}

std::string StockoBroker::authorize_url(const std::string& state) const { return build_authorize_url(cfg_, state); }

bool StockoBroker::login_with_code(const std::string& code, std::string* error) {
  HttpResponse resp = http_.request(build_token_request(cfg_, code));
  TokenResponse t = parse_token_response(resp);
  if (!t.ok) {
    if (error) *error = t.error;
    set_error(t.error);
    return false;
  }
  set_access_token(t.access_token, clk_.wall(), t.expires_in);
  return true;
}

HttpRequest StockoBroker::make_request(const std::string& method, const std::string& path_query,
                                       const std::string& body) const {
  HttpRequest r;
  r.method = method;
  r.url = cfg_.rest_base + path_query;
  std::string tok;
  {
    std::lock_guard<std::mutex> lk(mu_);
    tok = tokens_.token();
  }
  r.headers = {{"Authorization", "Bearer " + tok}, {"Accept", "application/json"}};
  if (!body.empty()) r.headers.emplace_back("Content-Type", "application/json");
  r.body = body;
  r.timeout_ms = cfg_.http_timeout_ms;
  return r;
}

double StockoBroker::backoff_for(int attempt) const { return std::min(30.0, double(1 << std::min(attempt, 5))); }

void StockoBroker::acquire_order_slot() const {
  for (;;) {
    double wait;
    {
      std::lock_guard<std::mutex> lk(mu_);
      wait = limiter_.wait_time(clk_.mono());
      if (wait <= 0) {
        limiter_.try_acquire(clk_.mono());
        return;
      }
    }
    clk_.sleep(wait);
  }
}

ApiResult StockoBroker::call_idempotent(const std::string& method, const std::string& path_query,
                                        const std::string& body) const {
  ApiResult r;
  for (int attempt = 0; attempt < std::max(1, cfg_.max_get_attempts); ++attempt) {
    if (needs_login(clk_.wall())) {
      r = ApiResult{};
      r.http_status = 401;
      r.error_code = 40000;
      r.message = "needs_login";
      return r;
    }
    r = parse_response(http_.request(make_request(method, path_query, body)));
    ErrorKind k = classify(r);
    if (k == ErrorKind::Auth) {
      std::lock_guard<std::mutex> lk(mu_);
      tokens_.invalidate();
      return r;
    }
    if (k == ErrorKind::RateLimited || k == ErrorKind::Server || k == ErrorKind::Transport) {
      if (attempt + 1 < cfg_.max_get_attempts) clk_.sleep(backoff_for(attempt));
      continue;
    }
    return r;
  }
  return r;
}

std::vector<StockoOrder> StockoBroker::fetch_orders(bool* ok) const {
  std::vector<StockoOrder> all;
  *ok = true;
  for (const char* type : {"pending", "completed"}) {
    ApiResult r = call_idempotent("GET", "/api/v1/orders?type=" + std::string(type) +
                                             "&client_id=" + url_encode(cfg_.account_id));
    if (!r.ok) {
      *ok = false;
      set_error("order book: " + describe(r));
      return {};
    }
    auto part = parse_orders(r);
    all.insert(all.end(), part.begin(), part.end());
  }
  return all;
}

std::optional<std::optional<StockoOrder>> StockoBroker::find_by_user_order_id(const std::string& uid) const {
  bool ok = false;
  auto orders = fetch_orders(&ok);
  if (!ok) return std::nullopt;
  for (auto& o : orders)
    if (o.user_order_id == uid) return std::optional<StockoOrder>(o);
  return std::optional<StockoOrder>();
}

std::string StockoBroker::exchange_for(const Instrument& ins) const {
  if (instruments_)
    if (auto* r = instruments_->by_token(ins.token); r && !r->exchange.empty()) return r->exchange;
  return cfg_.default_exchange;
}

double StockoBroker::tick_for(const Instrument& ins) const {
  if (instruments_)
    if (auto* r = instruments_->by_token(ins.token)) return r->tick_size;
  return cfg_.default_tick_size;
}

PlaceResult StockoBroker::place_order(const OrderIntent& intent, Seconds now) {
  auto fail = [&](const std::string& e) {
    set_error(e);
    return PlaceResult{false, "", e};
  };
  if (std::string v = validate_intent(intent, tick_for(intent.instrument)); !v.empty()) return fail("validation: " + v);
  if (needs_login(now)) return fail("needs_login");

  long long uid;
  {
    std::lock_guard<std::mutex> lk(mu_);
    uid = next_user_order_id_++;
  }
  const std::string uid_s = std::to_string(uid);
  const std::string body = build_place_body(intent, exchange_for(intent.instrument), cfg_.account_id, uid,
                                            cfg_.device, cfg_.algo_id);

  for (int attempt = 0; attempt < std::max(1, cfg_.max_place_attempts); ++attempt) {
    acquire_order_slot();
    ApiResult r = parse_response(http_.request(make_request("POST", "/api/v1/orders", body)));
    switch (classify(r)) {
      case ErrorKind::None: {
        auto ids = parse_place(r);
        if (!ids) return fail("broker returned no oms_order_id; order not placed");
        return PlaceResult{true, ids->oms_order_id, ""};
      }
      case ErrorKind::Auth: {
        std::lock_guard<std::mutex> lk(mu_);
        tokens_.invalidate();
        err_ = "needs_login";
        return PlaceResult{false, "", "needs_login"};
      }
      case ErrorKind::StaticIp: return fail(describe(r));
      case ErrorKind::Client: return fail(describe(r));
      case ErrorKind::RateLimited:  // refused before processing: safe to resend after backoff
        clk_.sleep(backoff_for(attempt));
        continue;
      case ErrorKind::Transport:
      case ErrorKind::Server: {
        // Outcome unknown. user_order_id is not deduplicated by the broker, so look
        // in the order book before resending.
        auto found = find_by_user_order_id(uid_s);
        if (!found)
          return fail("order outcome unknown after " + describe(r) + " and order book lookup failed (user_order_id " +
                      uid_s + "); NOT resent, reconcile manually");
        if (*found) return PlaceResult{true, (*found)->order.id, ""};
        clk_.sleep(backoff_for(attempt));
        continue;  // confirmed absent: resend
      }
    }
  }
  return fail("place_order retries exhausted (user_order_id " + uid_s + ")");
}

bool StockoBroker::cancel_order(const std::string& order_id, Seconds) {
  ApiResult r = call_idempotent("DELETE", "/api/v1/orders/" + url_encode(order_id) +
                                              "?client_id=" + url_encode(cfg_.account_id));
  if (!r.ok) set_error("cancel: " + describe(r));
  return r.ok;
}

PlaceResult StockoBroker::modify_order(const std::string& order_id, int new_qty, double new_price, Seconds now) {
  auto fail = [&](const std::string& e) {
    set_error(e);
    return PlaceResult{false, "", e};
  };
  if (needs_login(now)) return fail("needs_login");
  bool ok = false;
  auto orders = fetch_orders(&ok);
  if (!ok) return fail(last_error());
  auto it = std::find_if(orders.begin(), orders.end(), [&](const StockoOrder& o) { return o.order.id == order_id; });
  if (it == orders.end()) return fail("order not found in order book: " + order_id);
  if (it->order.status != OrderStatus::Open) return fail("order is not open");
  OrderIntent chk = it->order.intent;
  chk.qty = new_qty;
  chk.limit_price = new_price;
  if (std::string v = validate_intent(chk, tick_for(chk.instrument)); !v.empty()) return fail("validation: " + v);
  // PUT with the same fields is idempotent (sets absolute values), so retries are safe.
  ApiResult r = call_idempotent("PUT", "/api/v1/orders",
                                build_modify_body(*it, new_qty, new_price, cfg_.account_id, cfg_.device));
  if (!r.ok) return fail("modify: " + describe(r));
  return PlaceResult{true, order_id, ""};
}

std::vector<Position> StockoBroker::positions() const {
  ApiResult r = call_idempotent("GET", "/api/v1/positions?type=live&client_id=" + url_encode(cfg_.account_id));
  if (!r.ok) {
    set_error("positions: " + describe(r));
    return {};
  }
  return parse_positions(r);
}

std::vector<Order> StockoBroker::order_book() const {
  bool ok = false;
  auto so = fetch_orders(&ok);
  std::vector<Order> out;
  for (auto& o : so) out.push_back(std::move(o.order));
  return out;
}

std::vector<Fill> StockoBroker::trade_book() const {
  ApiResult r = call_idempotent("GET", "/api/v1/trades?client_id=" + url_encode(cfg_.account_id));
  if (!r.ok) {
    set_error("trades: " + describe(r));
    return {};
  }
  std::vector<Fill> out;
  for (auto& t : parse_trades(r)) out.push_back(std::move(t.fill));
  return out;
}

Funds StockoBroker::funds() const {
  ApiResult r = call_idempotent("GET", "/api/v1/funds/view?client_id=" + url_encode(cfg_.account_id) + "&type=all");
  if (!r.ok) {
    set_error("funds: " + describe(r));
    return {};
  }
  return parse_funds(r).value_or(Funds{});
}

void StockoBroker::subscribe_ticks(TickCallback cb) {
  std::lock_guard<std::mutex> lk(mu_);
  tick_cbs_.push_back(std::move(cb));
}
void StockoBroker::subscribe_fills(FillCallback cb) {
  std::lock_guard<std::mutex> lk(mu_);
  fill_cbs_.push_back(std::move(cb));
}

void StockoBroker::handle_frame(std::string_view bytes) {
  FeedMessage msg = decode_frame(bytes);
  std::vector<TickCallback> tcbs;
  std::vector<FillCallback> fcbs;
  {
    std::lock_guard<std::mutex> lk(mu_);
    tcbs = tick_cbs_;
    fcbs = fill_cbs_;
  }
  if (auto* m = std::get_if<MarketFrame>(&msg)) {
    if (!m->has_ltp) return;  // snapquote has no LTP
    for (auto& cb : tcbs) cb(m->tick);
  } else if (auto* trades = std::get_if<std::vector<TradeRecord>>(&msg)) {
    for (auto& t : *trades) {
      if (!t.trade_id.empty()) {
        std::lock_guard<std::mutex> lk(mu_);
        if (std::find(seen_trades_.begin(), seen_trades_.end(), t.trade_id) != seen_trades_.end()) continue;
        seen_trades_.push_back(t.trade_id);
      }
      for (auto& cb : fcbs) cb(t.fill);
    }
  }
  // Order updates (mode 11) carry status only; fills arrive via mode 12.
}

}  // namespace trendline::stocko
