#include "trendline/stocko/feed.hpp"

#include <algorithm>

namespace trendline::stocko {
namespace json = boost::json;

int exchange_code(const std::string& e) {
  if (e == "NSE") return 1;
  if (e == "NFO") return 2;
  if (e == "MCX") return 4;
  if (e == "BSE") return 6;
  if (e == "BFO") return 7;
  return 0;
}

double price_divisor(int) { return 100.0; }  // all streamed exchanges use 100

namespace {

struct Reader {
  const unsigned char* p;
  std::uint32_t u32(std::size_t off) const {
    return (std::uint32_t{p[off]} << 24) | (std::uint32_t{p[off + 1]} << 16) |
           (std::uint32_t{p[off + 2]} << 8) | std::uint32_t{p[off + 3]};
  }
  std::int32_t i32(std::size_t off) const { return static_cast<std::int32_t>(u32(off)); }
  std::int64_t i64(std::size_t off) const {
    return static_cast<std::int64_t>((std::uint64_t{u32(off)} << 32) | u32(off + 4));
  }
};

constexpr std::size_t kMarket = 102, kCompact = 42, kSnap = 166;

MarketFrame decode_market(const Reader& r) {
  MarketFrame m;
  m.mode = 1;
  m.exchange = r.p[1];
  const double d = price_divisor(m.exchange);
  m.tick.token = r.i32(2);
  m.tick.ltp = r.i32(6) / d;
  // LTT (10-13) is the trade time; fall back to the exchange timestamp (58-61) if 0.
  m.tick.time = r.i32(10) != 0 ? r.i32(10) : r.i32(58);
  m.has_ltp = true;
  m.volume = r.i32(18);
  m.bid = r.i32(22) / d;
  m.ask = r.i32(30) / d;
  m.open = r.i32(62) / d;
  m.high = r.i32(66) / d;
  m.low = r.i32(70) / d;
  m.close = r.i32(74) / d;
  m.oi = r.i32(94);
  return m;
}

MarketFrame decode_compact(const Reader& r) {
  MarketFrame m;
  m.mode = 2;
  m.exchange = r.p[1];
  const double d = price_divisor(m.exchange);
  m.tick.token = r.i32(2);
  m.tick.ltp = r.i32(6) / d;
  m.tick.time = r.i32(14);
  m.has_ltp = true;
  m.oi = r.i32(26);
  m.bid = r.i32(34) / d;
  m.ask = r.i32(38) / d;
  return m;
}

MarketFrame decode_snap(const Reader& r) {
  MarketFrame m;
  m.mode = 3;
  m.exchange = r.p[1];
  const double d = price_divisor(m.exchange);
  m.tick.token = r.i32(2);
  m.has_ltp = false;  // bytes 6-9 are an order count, NOT a price
  m.bid = r.i32(26) / d;
  m.ask = r.i32(86) / d;
  m.open = r.i32(130) / d;
  m.high = r.i32(134) / d;
  m.low = r.i32(138) / d;
  m.close = r.i32(142) / d;
  m.volume = r.i32(162);
  return m;
}

}  // namespace

FeedMessage decode_frame(std::string_view bytes) {
  if (bytes.empty()) return DecodeError{"empty frame"};
  Reader r{reinterpret_cast<const unsigned char*>(bytes.data())};
  const int mode = r.p[0];

  if (mode == 11 || mode == 12) {
    if (bytes.size() <= 5) return DecodeError{"update frame too short"};
    boost::system::error_code ec;
    json::value v = json::parse(bytes.substr(5), ec);
    if (ec || !v.is_object()) return DecodeError{"update frame JSON invalid"};
    const auto& o = v.as_object();
    if (mode == 11) return parse_order_json(o);
    // Trade update uses the {error:{code,message},result:[...]} shape.
    if (auto e = o.if_contains("error"); e && e->is_object()) {
      auto c = e->as_object().if_contains("code");
      if (c && c->is_int64() && c->as_int64() != 0) return DecodeError{"trade update carries error code"};
    }
    auto res = o.if_contains("result");
    if (!res || !res->is_array()) return DecodeError{"trade update has no result list"};
    // Ambiguity: docs call the per-trade field `filled_quantity` without saying whether it
    // is this trade's quantity or the order's cumulative fill. We treat it as per-trade.
    return parse_trade_items(res->as_array());
  }
  if (mode == 1) {
    if (bytes.size() < kMarket) return DecodeError{"marketdata frame too short"};
    return decode_market(r);
  }
  if (mode == 3) {
    if (bytes.size() < kSnap) return DecodeError{"snapquote frame too short"};
    return decode_snap(r);
  }
  // The compact frame's mode byte is not documented; identify it by length.
  if (bytes.size() == kCompact) return decode_compact(r);
  return DecodeError{"unknown frame mode " + std::to_string(mode)};
}

namespace {
json::array pairs_json(const std::vector<std::pair<int, std::int64_t>>& et) {
  json::array a;
  for (const auto& [e, t] : et) a.push_back(json::array{e, t});
  return a;
}
std::string action(const char* a, json::array v, const std::string& mode) {
  json::object o;
  o["a"] = a;
  o["v"] = std::move(v);
  o["m"] = mode;
  return json::serialize(o);
}
}  // namespace

std::string build_subscribe(const std::vector<std::pair<int, std::int64_t>>& et, const std::string& mode) {
  return action("subscribe", pairs_json(et), mode);
}
std::string build_unsubscribe(const std::vector<std::pair<int, std::int64_t>>& et, const std::string& mode) {
  return action("unsubscribe", pairs_json(et), mode);
}
std::string build_subscribe_updates(const std::string& client_id) {
  return action("subscribe", json::array{client_id, "web"}, "updates");
}
std::string build_heartbeat() { return R"({"a":"h","v":[],"m":""})"; }

// ---------------------------------------------------------------- FeedSession

void FeedSession::start(double now) {
  state_ = FeedState::Connecting;
  next_attempt_ = now;
  backoff_ = cfg_.backoff_initial;
  connect_requested_ = true;
}

void FeedSession::stop() {
  state_ = FeedState::Idle;
  connect_requested_ = false;
}

std::string FeedSession::subscribe_market(const std::vector<std::pair<int, std::int64_t>>& et,
                                          const std::string& mode) {
  for (const auto& p : et) market_subs_.insert({mode, p});
  return state_ == FeedState::Connected ? build_subscribe(et, mode) : std::string();
}

std::string FeedSession::unsubscribe_market(const std::vector<std::pair<int, std::int64_t>>& et,
                                            const std::string& mode) {
  for (const auto& p : et) market_subs_.erase({mode, p});
  return state_ == FeedState::Connected ? build_unsubscribe(et, mode) : std::string();
}

std::string FeedSession::subscribe_updates(const std::string& client_id) {
  update_subs_.insert(client_id);
  return state_ == FeedState::Connected ? build_subscribe_updates(client_id) : std::string();
}

std::vector<std::string> FeedSession::resubscribe_messages() const {
  std::vector<std::string> out;
  std::vector<std::string> modes;
  for (const auto& [m, p] : market_subs_)
    if (std::find(modes.begin(), modes.end(), m) == modes.end()) modes.push_back(m);
  for (const auto& m : modes) {
    std::vector<std::pair<int, std::int64_t>> et;
    for (const auto& [mm, p] : market_subs_)
      if (mm == m) et.push_back(p);
    out.push_back(build_subscribe(et, m));
  }
  for (const auto& c : update_subs_) out.push_back(build_subscribe_updates(c));
  return out;
}

std::vector<std::string> FeedSession::on_connected(double now) {
  if (state_ == FeedState::Idle) return {};  // stopped meanwhile
  state_ = FeedState::Connected;
  last_rx_ = now;
  last_hb_ = now;
  return resubscribe_messages();
}

void FeedSession::on_disconnected(double now) {
  if (state_ == FeedState::Idle) return;
  state_ = FeedState::Backoff;
  next_attempt_ = now + backoff_;
  backoff_ = std::min(cfg_.backoff_max, backoff_ * 2);
}

void FeedSession::on_frame(double now) {
  last_rx_ = now;
  backoff_ = cfg_.backoff_initial;  // healthy again
}

FeedAction FeedSession::poll(double now, std::vector<std::string>& outbound) {
  switch (state_) {
    case FeedState::Idle: return FeedAction::None;
    case FeedState::Connecting:
      if (connect_requested_) {
        connect_requested_ = false;
        return FeedAction::Connect;
      }
      return FeedAction::None;
    case FeedState::Backoff:
      if (now >= next_attempt_) {
        state_ = FeedState::Connecting;
        connect_requested_ = false;
        return FeedAction::Connect;
      }
      return FeedAction::None;
    case FeedState::Connected:
      if (now - last_rx_ > cfg_.stale_timeout) {
        on_disconnected(now);
        return FeedAction::Close;
      }
      if (now - last_hb_ >= cfg_.heartbeat_interval) {
        outbound.push_back(build_heartbeat());
        last_hb_ = now;
      }
      return FeedAction::None;
  }
  return FeedAction::None;
}

}  // namespace trendline::stocko
