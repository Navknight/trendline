#include "trendline/stocko/api.hpp"

#include <cmath>
#include <cstdio>
#include <cctype>
#include <cstdlib>

#include "trendline/stocko/status.hpp"

namespace trendline::stocko {
namespace json = boost::json;

std::string trim(const std::string& s) {
  std::size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

namespace {

double num(const json::value* v, double def = 0) {
  if (!v) return def;
  if (v->is_double()) return v->as_double();
  if (v->is_int64()) return static_cast<double>(v->as_int64());
  if (v->is_uint64()) return static_cast<double>(v->as_uint64());
  if (v->is_string()) {
    std::string s = trim(std::string(v->as_string()));
    if (s.empty()) return def;
    char* end = nullptr;
    double d = std::strtod(s.c_str(), &end);
    return end == s.c_str() ? def : d;
  }
  return def;
}

std::int64_t i64(const json::value* v, std::int64_t def = 0) {
  if (!v) return def;
  if (v->is_int64()) return v->as_int64();
  if (v->is_uint64()) return static_cast<std::int64_t>(v->as_uint64());
  if (v->is_double()) return static_cast<std::int64_t>(v->as_double());
  if (v->is_string()) {
    std::string s = trim(std::string(v->as_string()));
    if (s.empty()) return def;
    char* end = nullptr;
    long long x = std::strtoll(s.c_str(), &end, 10);
    return end == s.c_str() ? def : x;
  }
  return def;
}

std::string str(const json::value* v) {
  if (!v) return "";
  if (v->is_string()) return trim(std::string(v->as_string()));
  if (v->is_int64()) return std::to_string(v->as_int64());
  if (v->is_uint64()) return std::to_string(v->as_uint64());
  return "";
}

const json::value* get(const json::object& o, const char* k) { return o.if_contains(k); }

Side side_of(const std::string& s) { return canonical_status(s) == "SELL" ? Side::Sell : Side::Buy; }

Product product_of(const std::string& s) {
  return canonical_status(s) == "MIS" ? Product::Intraday : Product::Normal;
}

}  // namespace

std::string product_string(Product p) { return p == Product::Intraday ? "MIS" : "NRML"; }

ApiResult parse_response(const HttpResponse& resp) {
  ApiResult r;
  r.http_status = resp.status;
  if (resp.transport_failed()) {
    r.error_code = -1;
    r.message = "transport failure: " + resp.error;
    return r;
  }
  boost::system::error_code ec;
  json::value v = json::parse(resp.body, ec);
  const bool http_ok = resp.status / 100 == 2;
  if (ec || !v.is_object()) {
    r.error_code = -2;
    r.message = "unparseable response (HTTP " + std::to_string(resp.status) + ")";
    return r;
  }
  const auto& o = v.as_object();
  if (auto e = get(o, "error"); e && e->is_object()) {  // {error:{code,message},result}
    const auto& eo = e->as_object();
    r.error_code = i64(get(eo, "code"));
    r.message = str(get(eo, "message"));
    r.ok = http_ok && r.error_code == 0;
    if (auto d = get(o, "result")) r.data = *d;
    return r;
  }
  if (auto s = get(o, "status")) {  // {status,message,data}
    r.ok = http_ok && s->is_string() && canonical_status(std::string(s->as_string())) == "SUCCESS";
    r.error_code = i64(get(o, "error_code"));
    r.message = str(get(o, "message"));
    if (auto d = get(o, "data")) r.data = *d;
    if (!r.ok && r.error_code == 0) r.error_code = resp.status;
    return r;
  }
  r.error_code = -2;
  r.message = "unrecognised response envelope (HTTP " + std::to_string(resp.status) + ")";
  return r;
}

ErrorKind classify(const ApiResult& r) {
  if (r.ok) return ErrorKind::None;
  if (r.http_status == 0) return ErrorKind::Transport;
  if (r.http_status == 429) return ErrorKind::RateLimited;
  if (r.error_code == 40300 || r.http_status == 403) return ErrorKind::StaticIp;
  if (r.http_status >= 500) return ErrorKind::Server;
  if (r.http_status / 100 == 2 && r.error_code == -2) return ErrorKind::Server;  // garbled 2xx: outcome unknown
  if (r.http_status == 401 || r.error_code == 40000) return ErrorKind::Auth;
  return ErrorKind::Client;
}

std::string describe(const ApiResult& r) {
  switch (classify(r)) {
    case ErrorKind::StaticIp:
      return "static IP not registered (40300): send orders from the registered IPv4";
    case ErrorKind::Auth: return "unauthorised (token expired?) needs_login";
    case ErrorKind::RateLimited: return "rate limited (HTTP 429)";
    default: break;
  }
  std::string s = "HTTP " + std::to_string(r.http_status);
  if (r.error_code > 0) s += " code " + std::to_string(r.error_code);
  if (!r.message.empty()) s += ": " + r.message;
  return s;
}

StockoOrder parse_order_json(const json::object& o) {
  StockoOrder so;
  Order& ord = so.order;
  ord.id = str(get(o, "oms_order_id"));
  so.user_order_id = str(get(o, "user_order_id"));
  so.exchange_order_id = str(get(o, "exchange_order_id"));
  so.exchange = str(get(o, "exchange"));
  Instrument& ins = ord.intent.instrument;
  ins.symbol = str(get(o, "trading_symbol"));
  ins.token = i64(get(o, "instrument_token"));
  int lot = static_cast<int>(i64(get(o, "lot_size")));
  if (lot <= 0) lot = static_cast<int>(i64(get(o, "lotsize")));
  ins.lot_size = lot > 0 ? lot : 1;
  ord.intent.side = side_of(str(get(o, "order_side")));
  ord.intent.qty = static_cast<int>(i64(get(o, "quantity")));
  ord.intent.limit_price = num(get(o, "price"));
  ord.intent.type = canonical_status(str(get(o, "order_type"))) == "MARKET" ||
                            canonical_status(str(get(o, "order_type"))) == "MKT"
                        ? OrderType::Market
                        : OrderType::Limit;
  ord.intent.product = product_of(str(get(o, "product")));
  ord.status = normalize_status(str(get(o, "order_status")));
  ord.filled_qty = static_cast<int>(i64(get(o, "filled_quantity")));
  double avg = num(get(o, "average_price"));
  if (avg == 0) avg = num(get(o, "average_trade_price"));
  ord.avg_fill_price = avg;
  std::string rr = str(get(o, "rejection_reason"));
  ord.reject_reason = (rr == "--" || canonical_status(rr) == "NONE") ? "" : rr;
  ord.placed_at = i64(get(o, "order_entry_time"));
  return so;
}

std::optional<PlacedIds> parse_place(const ApiResult& r) {
  if (!r.ok || !r.data.is_object()) return std::nullopt;
  const auto& d = r.data.as_object();
  PlacedIds ids;
  ids.oms_order_id = str(get(d, "oms_order_id"));
  ids.user_order_id = str(get(d, "user_order_id"));
  if (ids.oms_order_id.empty()) return std::nullopt;  // docs: empty id means not placed
  return ids;
}

std::vector<StockoOrder> parse_orders(const ApiResult& r) {
  std::vector<StockoOrder> out;
  if (!r.ok || !r.data.is_object()) return out;
  auto arr = get(r.data.as_object(), "orders");
  if (!arr || !arr->is_array()) return out;
  for (const auto& it : arr->as_array())
    if (it.is_object()) out.push_back(parse_order_json(it.as_object()));
  return out;
}

std::vector<TradeRecord> parse_trade_items(const json::array& items) {
  std::vector<TradeRecord> out;
  for (const auto& it : items) {
    if (!it.is_object()) continue;
    const auto& o = it.as_object();
    TradeRecord t;
    t.fill.order_id = str(get(o, "oms_order_id"));
    t.fill.instrument.symbol = str(get(o, "trading_symbol"));
    t.fill.instrument.token = i64(get(o, "instrument_token"));
    t.fill.side = side_of(str(get(o, "order_side")));
    // REST: trade_quantity; stream: filled_quantity (see ambiguity note in feed.cpp).
    t.fill.qty = static_cast<int>(get(o, "trade_quantity") ? i64(get(o, "trade_quantity"))
                                                            : i64(get(o, "filled_quantity")));
    t.fill.price = num(get(o, "trade_price"));
    t.fill.time = get(o, "trade_time") ? i64(get(o, "trade_time")) : i64(get(o, "exchange_time"));
    t.trade_id = str(get(o, "trade_id"));
    if (t.trade_id.empty()) t.trade_id = str(get(o, "trade_number"));
    out.push_back(std::move(t));
  }
  return out;
}

std::vector<TradeRecord> parse_trades(const ApiResult& r) {
  if (!r.ok || !r.data.is_object()) return {};
  auto arr = get(r.data.as_object(), "trades");
  if (!arr || !arr->is_array()) return {};
  return parse_trade_items(arr->as_array());
}

std::vector<Position> parse_positions(const ApiResult& r) {
  std::vector<Position> out;
  if (!r.ok || !r.data.is_array()) return out;
  for (const auto& it : r.data.as_array()) {
    if (!it.is_object()) continue;
    const auto& o = it.as_object();
    Position p;
    p.instrument.symbol = str(get(o, "trading_symbol"));
    p.instrument.token = i64(get(o, "instrument_token"));
    int lot = static_cast<int>(i64(get(o, "lotsize")));
    p.instrument.lot_size = lot > 0 ? lot : 1;
    p.net_qty = static_cast<int>(i64(get(o, "net_quantity")));
    // Docs: for a short position read average_sell_price instead.
    if (p.net_qty > 0) p.avg_price = num(get(o, "average_buy_price"));
    else if (p.net_qty < 0) p.avg_price = num(get(o, "average_sell_price"));
    p.realised = num(get(o, "realized_mtm"));
    p.last_price = num(get(o, "ltp"));
    out.push_back(std::move(p));
  }
  return out;
}

std::optional<Funds> parse_funds(const ApiResult& r) {
  if (!r.ok || !r.data.is_object()) return std::nullopt;
  auto vals = get(r.data.as_object(), "values");
  if (!vals || !vals->is_array()) return std::nullopt;
  Funds f;
  bool found = false;
  for (const auto& row : vals->as_array()) {
    if (!row.is_array() || row.as_array().empty()) continue;
    const auto& cells = row.as_array();
    std::string label = canonical_status(str(&cells[0]));  // upper, alnum only
    double* target = label == "AVAILABLE" ? &f.available : label == "MARGINUSED" ? &f.used_margin : nullptr;
    if (!target) continue;
    // Sum all segment columns (EQUITY1-ALL + COMMODITY-ALL ...).
    for (std::size_t i = 1; i < cells.size(); ++i) *target += num(&cells[i]);
    found = true;
  }
  if (!found) return std::nullopt;
  return f;
}

std::string validate_intent(const OrderIntent& in, double tick) {
  if (in.type != OrderType::Limit) return "MARKET orders are not allowed (LIMIT only)";
  if (in.qty <= 0) return "quantity must be positive";
  if (in.instrument.lot_size > 0 && in.qty % in.instrument.lot_size != 0)
    return "quantity " + std::to_string(in.qty) + " is not a multiple of lot size " +
           std::to_string(in.instrument.lot_size);
  if (!(in.limit_price > 0)) return "limit price must be positive";
  if (tick > 0) {
    double n = std::llround(in.limit_price / tick);
    if (n < 1 || std::fabs(in.limit_price - n * tick) > 1e-6)
      return "price is not a multiple of tick size " + std::to_string(tick);
  }
  return "";
}

std::string build_place_body(const OrderIntent& in, const std::string& exchange,
                             const std::string& account_id, long long user_order_id,
                             const std::string& device, const std::string& algo_id) {
  json::object o;
  o["client_id"] = account_id;
  o["exchange"] = exchange;
  o["instrument_token"] = in.instrument.token;
  o["order_side"] = in.side == Side::Buy ? "BUY" : "SELL";
  o["order_type"] = "LIMIT";
  o["product"] = product_string(in.product);
  o["quantity"] = in.qty;
  o["price"] = in.limit_price;
  o["trigger_price"] = 0;
  o["validity"] = "DAY";
  o["user_order_id"] = user_order_id;
  o["device"] = device;
  o["execution_type"] = "REGULAR";
  if (!algo_id.empty()) o["oauth_algo_id"] = algo_id;
  return json::serialize(o);
}

std::string build_modify_body(const StockoOrder& ex, int new_qty, double new_price,
                              const std::string& account_id, const std::string& device) {
  json::object o;
  o["oms_order_id"] = ex.order.id;
  o["exchange_order_id"] = ex.exchange_order_id;
  o["client_id"] = account_id;
  o["exchange"] = ex.exchange;
  o["instrument_token"] = ex.order.intent.instrument.token;
  o["order_side"] = ex.order.intent.side == Side::Buy ? "BUY" : "SELL";
  o["order_type"] = "LIMIT";
  o["product"] = product_string(ex.order.intent.product);
  // Modify takes quantity / price / user_order_id as numeric strings (docs).
  o["quantity"] = std::to_string(new_qty);
  char pbuf[64];
  std::snprintf(pbuf, sizeof pbuf, "%.2f", new_price);
  o["price"] = std::string(pbuf);
  o["trigger_price"] = 0;
  o["validity"] = "DAY";
  o["disclosed_quantity"] = 0;
  o["user_order_id"] = ex.user_order_id;
  o["device"] = device;
  o["execution_type"] = "REGULAR";
  return json::serialize(o);
}

}  // namespace trendline::stocko
