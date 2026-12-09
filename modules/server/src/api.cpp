#include "trendline/server/api.hpp"

#include <boost/json.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <fstream>
#include <random>
#include <sstream>

namespace trendline::server {
namespace json = boost::json;

Seconds wall_clock_seconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

std::string random_token() {
  std::random_device rd;
  static const char* hex = "0123456789abcdef";
  std::string t;
  for (int i = 0; i < 32; ++i) {
    unsigned v = rd();
    t += hex[v & 15];
    t += hex[(v >> 8) & 15];
  }
  return t;
}

// ---------------------------------------------------------------- config

const std::vector<Bound>& config_bounds() {
  static const std::vector<Bound> b = {
      {"profit_lock_trigger", 500, 10000000, 100},
      {"max_giveback_fraction", 0.05, 0.9, 0.05},
      {"max_daily_loss", 500, 10000000, 100},
      {"max_trades_per_day", 1, 200, 1},
      {"cooldown_seconds", 60, 7200, 30},
      {"reentry_after_loss_seconds", 0, 3600, 30},
      {"override_wait_seconds", 30, 3600, 30},
  };
  return b;
}

std::string config_to_json(const RiskConfig& c) {
  json::object o;
  o["profit_lock_trigger"] = c.profit_lock_trigger;
  o["max_giveback_fraction"] = c.max_giveback_fraction;
  o["max_daily_loss"] = c.max_daily_loss;
  o["max_trades_per_day"] = c.max_trades_per_day;
  o["cooldown_seconds"] = c.cooldown_seconds;
  o["reentry_after_loss_seconds"] = c.reentry_after_loss_seconds;
  o["override_wait_seconds"] = c.override_wait_seconds;
  return json::serialize(o);
}

std::string parse_config(const std::string& text, RiskConfig& base) {
  boost::system::error_code ec;
  json::value v = json::parse(text, ec);
  if (ec || !v.is_object()) return "Settings must be sent as a JSON object.";
  RiskConfig c = base;
  for (const auto& [key, val] : v.as_object()) {
    const std::string k(key);
    const Bound* b = nullptr;
    for (const auto& x : config_bounds())
      if (k == x.key) b = &x;
    if (!b) return "Unknown setting: " + k;
    if (!val.is_number()) return "Setting " + k + " must be a number.";
    const double d = val.to_number<double>();
    if (!std::isfinite(d) || d < b->min || d > b->max) {
      std::ostringstream m;
      m << "Setting " << k << " must be between " << b->min << " and " << b->max << ".";
      return m.str();
    }
    const bool integral = k != "max_giveback_fraction" && k != "profit_lock_trigger" && k != "max_daily_loss";
    if (integral && d != std::floor(d)) return "Setting " + k + " must be a whole number.";
    if (k == "profit_lock_trigger") c.profit_lock_trigger = d;
    else if (k == "max_giveback_fraction") c.max_giveback_fraction = d;
    else if (k == "max_daily_loss") c.max_daily_loss = d;
    else if (k == "max_trades_per_day") c.max_trades_per_day = static_cast<int>(d);
    else if (k == "cooldown_seconds") c.cooldown_seconds = static_cast<Seconds>(d);
    else if (k == "reentry_after_loss_seconds") c.reentry_after_loss_seconds = static_cast<Seconds>(d);
    else if (k == "override_wait_seconds") c.override_wait_seconds = static_cast<Seconds>(d);
  }
  base = c;
  return "";
}

bool load_config_file(const std::string& path, RiskConfig& out) {
  std::ifstream f(path);
  if (!f) return false;
  std::stringstream ss;
  ss << f.rdbuf();
  RiskConfig c = out;
  if (!parse_config(ss.str(), c).empty()) return false;
  out = c;
  return true;
}

// ---------------------------------------------------------------- helpers

namespace {

HttpResponse reply(int status, const json::value& v) { return {status, "application/json", json::serialize(v)}; }
HttpResponse error(int status, const std::string& msg) {
  json::object o;
  o["error"] = msg;
  return reply(status, o);
}

std::string strip_query(const std::string& target) { return target.substr(0, target.find('?')); }

bool ct_equal(std::string_view a, std::string_view b) {
  unsigned char diff = a.size() != b.size();
  const size_t n = std::min(a.size(), b.size());
  for (size_t i = 0; i < n; ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
  return diff == 0;
}

int day_key(Seconds t) {
  std::time_t tt = static_cast<std::time_t>(t);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &tt);
#else
  localtime_r(&tt, &tm);
#endif
  return (tm.tm_year + 1900) * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday;
}

double round_tick(double px) { return std::round(px / 0.05) * 0.05; }

json::object instrument_json(const Instrument& i) {
  json::object o;
  o["symbol"] = i.symbol;
  o["token"] = i.token;
  o["lot_size"] = i.lot_size;
  o["strike"] = i.strike;
  o["option_type"] = i.option_type == OptionType::Call ? "CE" : i.option_type == OptionType::Put ? "PE" : "";
  return o;
}

json::object decision_json(const Event& e) {
  json::object o;
  o["time"] = e.time;
  for (const auto& [k, v] : e.fields) o[k] = v;
  return o;
}

}  // namespace

// ---------------------------------------------------------------- Api

Api::Api(IBroker& broker, RiskGate& gate, OrderPipeline& pipeline, PnlTracker& pnl,
         const InMemoryEventLog& log, RiskConfig active_config, Options opt)
    : broker_(broker), gate_(gate), pipe_(pipeline), pnl_(pnl), log_(log), opt_(std::move(opt)),
      port_(opt_.port), active_(active_config), saved_(active_config) {
  if (!opt_.clock) opt_.clock = wall_clock_seconds;
  broker_.subscribe_ticks([this](const Tick& t) {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    ltp_[t.token] = t.ltp;
    day_peak_ = std::max(day_peak_, pnl_.day_pnl());
    refresh(opt_.clock());
  });
  broker_.subscribe_fills([this](const Fill& f) {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    if (f.opened_trade) ++trades_today_;
    fills_.push_back({f.time, f.instrument.symbol, f.side == Side::Buy ? "BUY" : "SELL", f.qty, f.price,
                      f.costs, f.realised_pnl});
  });
}

void Api::run_exclusive(const std::function<void()>& fn) {
  {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    fn();
    refresh(opt_.clock());
  }
  if (notify_) notify_();
}

bool Api::host_ok(std::string_view host) const {
  std::string h(host);
  std::string name = h, port;
  if (!h.empty() && h[0] == '[') {  // [::1]:port
    const auto e = h.find(']');
    if (e == std::string::npos) return false;
    name = h.substr(0, e + 1);
    if (e + 1 < h.size()) {
      if (h[e + 1] != ':') return false;
      port = h.substr(e + 2);
    }
  } else if (const auto c = h.find(':'); c != std::string::npos) {
    name = h.substr(0, c);
    port = h.substr(c + 1);
  }
  if (name != "127.0.0.1" && name != "localhost" && name != "[::1]") return false;
  if (!port.empty() && port != std::to_string(port_)) return false;
  return true;
}

bool Api::origin_ok(std::string_view origin) const {
  if (origin.empty()) return true;
  const std::string o(origin);
  const std::string pre = "http://";
  if (o.compare(0, pre.size(), pre) != 0) return false;
  return host_ok(o.substr(pre.size()));
}

bool Api::token_ok(std::string_view token) const { return !opt_.token.empty() && ct_equal(token, opt_.token); }

void Api::refresh(Seconds now) {
  const bool l = gate_.locked(now);
  if (l && !was_locked_) {
    locked_since_ = now;
    locked_until_ = now + active_.cooldown_seconds;
    override_ready_at_ = -1;
    peak_at_lock_ = gate_.peak_pnl();
    pnl_at_lock_ = pnl_.day_pnl();
    if (peak_at_lock_ >= active_.profit_lock_trigger && pnl_at_lock_ > -active_.max_daily_loss) {
      lock_kind_ = "profit_protection";
      lock_reason_ = "Profit protection: you gave back part of today's gains.";
    } else {
      lock_kind_ = "max_loss";
      lock_reason_ = "Max daily loss reached.";
    }
  }
  if (!l) {
    locked_until_ = 0;
    override_ready_at_ = -1;
  }
  was_locked_ = l;
}

std::string Api::override_json(Seconds now) {
  json::object o;
  const bool locked = was_locked_;
  const bool requested = locked && override_ready_at_ >= 0;
  o["requested"] = requested;
  o["ready"] = requested && now >= override_ready_at_;
  o["ready_in"] = requested ? std::max<Seconds>(0, override_ready_at_ - now) : 0;
  o["wait_seconds"] = active_.override_wait_seconds;
  o["used"] = gate_.overrides_used();
  return json::serialize(o);
}

std::string Api::state_locked(Seconds now) {
  refresh(now);
  json::object o;
  const double day = pnl_.day_pnl();
  day_peak_ = std::max(day_peak_, day);
  o["now"] = now;
  o["day_pnl"] = day;
  o["peak"] = gate_.peak_pnl();
  o["day_peak"] = day_peak_;
  o["floor"] = gate_.floor();
  o["floor_armed"] = gate_.peak_pnl() >= active_.profit_lock_trigger;
  o["trades_today"] = trades_today_;
  o["max_trades"] = active_.max_trades_per_day;
  o["overrides_used"] = gate_.overrides_used();
  o["demo"] = opt_.demo;
  o["config_pending"] = pending_;

  const bool locked = was_locked_;
  const char* status = locked ? "locked"
                       : trades_today_ >= active_.max_trades_per_day ? "trade_limit"
                       : gate_.peak_pnl() >= active_.profit_lock_trigger ? "protecting"
                                                                         : "ok";
  o["status"] = status;
  json::object lock;
  lock["locked"] = locked;
  lock["kind"] = locked ? lock_kind_ : "";
  lock["reason"] = locked ? lock_reason_ : "";
  lock["peak_at_lock"] = peak_at_lock_;
  lock["pnl_at_lock"] = pnl_at_lock_;
  lock["remaining"] = locked ? std::max<Seconds>(0, locked_until_ - now) : 0;
  lock["total"] = active_.cooldown_seconds;
  o["lock"] = lock;
  o["override"] = json::parse(override_json(now));

  json::array pos;
  for (const auto& p : broker_.positions()) {
    if (p.net_qty == 0) continue;
    json::object j = instrument_json(p.instrument);
    j["net_qty"] = p.net_qty;
    j["avg_price"] = p.avg_price;
    j["last_price"] = p.last_price;
    j["pnl"] = p.net_pnl();
    pos.push_back(j);
  }
  o["positions"] = pos;
  int open = 0;
  for (const auto& od : broker_.order_book()) open += od.status == OrderStatus::Open;
  o["open_orders"] = open;
  const Funds f = broker_.funds();
  o["funds"] = json::object{{"available", f.available}, {"used_margin", f.used_margin}};

  json::array dec;
  const auto& ev = log_.events();
  int n = 0;
  for (auto it = ev.rbegin(); it != ev.rend() && n < 15; ++it) {
    if (it->kind != "decision") continue;
    dec.push_back(decision_json(*it));
    ++n;
  }
  o["recent_decisions"] = dec;
  return json::serialize(o);
}

std::string Api::state_json() {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  return state_locked(opt_.clock());
}

// ---------------------------------------------------------------- routing

HttpResponse Api::handle(const HttpRequest& req) {
  if (!host_ok(req.host)) return error(403, "Forbidden host");
  if (!origin_ok(req.origin)) return error(403, "Forbidden origin");
  static const std::string bearer = "Bearer ";
  std::string tok;
  if (req.authorization.compare(0, bearer.size(), bearer) == 0) tok = req.authorization.substr(bearer.size());
  if (!token_ok(tok)) return error(401, "Missing or wrong access token");

  const bool mutating = req.method == "POST" || req.method == "PUT";
  if (mutating && req.content_type.find("application/json") == std::string::npos)
    return error(415, "Content-Type must be application/json");
  if (req.body.size() > 16 * 1024) return error(413, "Request too large");

  const std::string path = strip_query(req.target);
  HttpResponse resp;
  bool changed = false;
  {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    const Seconds now = opt_.clock();
    refresh(now);
    const std::string& m = req.method;
    if (path == "/api/state") {
      resp = m == "GET" ? HttpResponse{200, "application/json", state_locked(now)} : error(405, "Use GET");
    } else if (path == "/api/instruments") {
      if (m != "GET") return error(405, "Use GET");
      json::array a;
      for (const auto& i : opt_.instruments) {
        auto o = instrument_json(i);
        auto it = ltp_.find(i.token);
        o["ltp"] = it == ltp_.end() ? 0.0 : it->second;
        a.push_back(o);
      }
      resp = reply(200, json::object{{"instruments", a}, {"max_lots", opt_.max_lots}});
    } else if (path == "/api/order") {
      resp = m == "POST" ? post_order(req.body) : error(405, "Use POST");
      changed = true;
    } else if (path == "/api/flatten") {
      resp = m == "POST" ? post_flatten() : error(405, "Use POST");
      changed = true;
    } else if (path == "/api/override/request") {
      resp = m == "POST" ? post_override(req.body) : error(405, "Use POST");
      changed = true;
    } else if (path == "/api/override/status") {
      resp = m == "GET" ? HttpResponse{200, "application/json", override_json(now)} : error(405, "Use GET");
    } else if (path == "/api/config") {
      if (m == "GET") resp = get_config();
      else if (m == "PUT") { resp = put_config(req.body); changed = true; }
      else resp = error(405, "Use GET or PUT");
    } else if (path == "/api/journal") {
      resp = m == "GET" ? get_journal() : error(405, "Use GET");
    } else {
      resp = error(404, "Not found");
    }
    refresh(opt_.clock());
  }
  if (changed && notify_) notify_();
  return resp;
}

// ---------------------------------------------------------------- orders

static json::object submit_json(const SubmitResult& r) {
  json::object o;
  o["allowed"] = r.decision.allowed;
  o["reason"] = r.decision.reason;
  o["order_id"] = r.order_id;
  o["broker_error"] = r.broker_error;
  o["placed"] = r.decision.allowed && r.broker_error.empty() && !r.order_id.empty();
  return o;
}

HttpResponse Api::post_order(const std::string& body) {
  boost::system::error_code ec;
  json::value v = json::parse(body, ec);
  if (ec || !v.is_object()) return error(400, "Order must be a JSON object.");
  const auto& o = v.as_object();
  auto num = [&](const char* k, double& out) {
    auto it = o.find(k);
    if (it == o.end() || !it->value().is_number()) return false;
    out = it->value().to_number<double>();
    return std::isfinite(out);
  };
  double token = 0, lots = 0, px = 0;
  if (!num("token", token) || !num("lots", lots) || !num("limit_price", px))
    return error(400, "Please choose a contract, number of lots and a limit price.");
  auto sd = o.find("side");
  if (sd == o.end() || !sd->value().is_string()) return error(400, "Side must be BUY or SELL.");
  const std::string side = std::string(sd->value().as_string());
  if (side != "BUY" && side != "SELL") return error(400, "Side must be BUY or SELL.");
  if (lots != std::floor(lots) || lots < 1 || lots > opt_.max_lots)
    return error(400, "Lots must be a whole number from 1 to " + std::to_string(opt_.max_lots) + ".");
  if (px <= 0 || px > 1000000) return error(400, "Limit price must be above zero.");

  const Instrument* inst = nullptr;
  for (const auto& i : opt_.instruments)
    if (i.token == static_cast<std::int64_t>(token)) inst = &i;
  if (!inst) return error(400, "Unknown contract.");
  auto lt = ltp_.find(inst->token);
  if (lt != ltp_.end() && lt->second > 0 && std::fabs(px - lt->second) > 0.25 * lt->second)
    return error(400, "That price is far from the current price (" + std::to_string(lt->second).substr(0, 8) +
                          "). Please check it.");

  OrderIntent in;
  in.instrument = *inst;
  in.side = side == "BUY" ? Side::Buy : Side::Sell;
  in.qty = static_cast<int>(lots) * inst->lot_size;
  in.limit_price = round_tick(px);
  in.tag = "ui";
  auto r = pipe_.submit(in, opt_.clock());
  return reply(200, submit_json(r));
}

HttpResponse Api::post_flatten() {
  const Seconds now = opt_.clock();
  json::array results;
  int closed = 0, failed = 0, cancelled = 0;
  for (const auto& od : broker_.order_book())
    if (od.status == OrderStatus::Open && pipe_.cancel(od.id, now)) ++cancelled;
  for (const auto& p : broker_.positions()) {
    if (p.net_qty == 0) continue;
    json::object item = instrument_json(p.instrument);
    if (p.last_price <= 0) {
      item["ok"] = false;
      item["error"] = "No live price yet";
      ++failed;
      results.push_back(item);
      continue;
    }
    OrderIntent in;
    in.instrument = p.instrument;
    in.side = p.net_qty > 0 ? Side::Sell : Side::Buy;
    in.qty = std::abs(p.net_qty);
    // Marketable limit: 1% through the last price so it fills, capped by the limit itself.
    in.limit_price = std::max(0.05, round_tick(p.last_price * (p.net_qty > 0 ? 0.99 : 1.01)));
    in.tag = "flatten";
    auto r = pipe_.submit(in, now);
    const bool ok = r.decision.allowed && r.broker_error.empty() && !r.order_id.empty();
    item["ok"] = ok;
    item["error"] = ok ? "" : (r.decision.allowed ? r.broker_error : r.decision.reason);
    ok ? ++closed : ++failed;
    results.push_back(item);
  }
  json::object o;
  o["closed"] = closed;
  o["failed"] = failed;
  o["cancelled_orders"] = cancelled;
  o["results"] = results;
  return reply(200, o);
}

HttpResponse Api::post_override(const std::string& body) {
  boost::system::error_code ec;
  json::value v = json::parse(body, ec);
  if (ec || !v.is_object()) return error(400, "Please send a reason.");
  auto it = v.as_object().find("reason");
  if (it == v.as_object().end() || !it->value().is_string()) return error(400, "Please type a reason.");
  std::string reason(it->value().as_string());
  const auto b = reason.find_first_not_of(" \t\r\n");
  if (b == std::string::npos) return error(400, "Please type a reason - it is saved in your journal.");
  reason = reason.substr(b, reason.find_last_not_of(" \t\r\n") - b + 1);
  if (reason.size() > 500) return error(400, "Reason is too long (500 characters max).");
  const Seconds now = opt_.clock();
  if (!was_locked_) return error(409, "You are not in a cooldown - nothing to override.");
  if (override_ready_at_ >= 0) return error(409, "An override is already waiting.");
  if (!pipe_.request_override(reason, now)) return error(400, "Please type a reason.");
  override_ready_at_ = now + active_.override_wait_seconds;
  return {200, "application/json", override_json(now)};
}

// ---------------------------------------------------------------- config

bool Api::config_can_apply_now(Seconds now) const {
  if (gate_.locked(now) || gate_.peak_pnl() != 0 || trades_today_ != 0 || pnl_.day_pnl() != 0) return false;
  for (const auto& p : broker_.positions())
    if (p.net_qty != 0) return false;
  return true;
}

HttpResponse Api::get_config() {
  json::object o;
  o["config"] = json::parse(config_to_json(saved_));
  o["active"] = json::parse(config_to_json(active_));
  o["pending"] = pending_;
  json::object bounds;
  for (const auto& b : config_bounds())
    bounds[b.key] = json::object{{"min", b.min}, {"max", b.max}, {"step", b.step}};
  o["bounds"] = bounds;
  return reply(200, o);
}

HttpResponse Api::put_config(const std::string& body) {
  RiskConfig c = saved_;
  const std::string err = parse_config(body, c);
  if (!err.empty()) return error(400, err);
  saved_ = c;
  if (!opt_.config_path.empty()) {
    std::ofstream f(opt_.config_path, std::ios::trunc);
    f << config_to_json(saved_) << "\n";
  }
  // The gate has no setter yet, and rebuilding it mid-day would erase a cooldown
  // (a loophole), so a change is applied immediately only on a clean slate.
  const Seconds now = opt_.clock();
  if (config_can_apply_now(now)) {
    gate_ = RiskGate(saved_);
    active_ = saved_;
    pending_ = false;
  } else {
    pending_ = true;
  }
  auto r = get_config();
  return r;
}

// ---------------------------------------------------------------- journal

HttpResponse Api::get_journal() {
  const Seconds now = opt_.clock();
  const int today = day_key(now);
  json::array timeline;
  int blocks = 0, allowed = 0, ov_req = 0;
  json::array overrides, blocked_reasons;
  for (const auto& e : log_.events()) {
    if (day_key(e.time) != today) continue;
    json::object o = decision_json(e);
    o["kind"] = e.kind;
    if (e.kind == "decision") {
      if (e.get("allowed") == "true") ++allowed;
      else { ++blocks; }
    } else if (e.kind == "override_requested") {
      ++ov_req;
      overrides.push_back(json::object{{"time", e.time}, {"reason", e.get("reason")}, {"accepted", e.get("accepted")}});
    }
    timeline.push_back(o);
  }
  for (const auto& f : fills_) {
    if (day_key(f.time) != today) continue;
    timeline.push_back(json::object{{"time", f.time}, {"kind", "fill"}, {"symbol", f.symbol}, {"side", f.side},
                                    {"qty", f.qty}, {"price", f.price}, {"costs", f.costs}, {"realised", f.realised}});
  }
  std::stable_sort(timeline.begin(), timeline.end(), [](const json::value& a, const json::value& b) {
    return a.as_object().at("time").to_number<long long>() < b.as_object().at("time").to_number<long long>();
  });
  const double day = pnl_.day_pnl();
  day_peak_ = std::max(day_peak_, day);
  json::object s;
  s["peak"] = day_peak_;
  s["close"] = day;
  s["money_left_on_table"] = std::max(0.0, day_peak_ - day);
  s["blocks"] = blocks;
  s["orders_allowed"] = allowed;
  s["override_requests"] = ov_req;
  s["overrides_used"] = gate_.overrides_used();
  s["trades"] = trades_today_;
  json::object o;
  o["summary"] = s;
  o["overrides"] = overrides;
  o["timeline"] = timeline;
  return reply(200, o);
}

}  // namespace trendline::server
