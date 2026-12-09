#include <gtest/gtest.h>

#include <algorithm>
#include <boost/json.hpp>

#include "trendline/stocko/feed.hpp"

using namespace trendline;
using namespace trendline::stocko;

namespace {
void put32(std::string& b, std::size_t off, std::int32_t v) {
  auto u = static_cast<std::uint32_t>(v);
  for (int i = 0; i < 4; ++i) b[off + static_cast<std::size_t>(i)] = static_cast<char>((u >> (24 - 8 * i)) & 0xff);
}
void put64(std::string& b, std::size_t off, std::int64_t v) {
  auto u = static_cast<std::uint64_t>(v);
  for (int i = 0; i < 8; ++i) b[off + static_cast<std::size_t>(i)] = static_cast<char>((u >> (56 - 8 * i)) & 0xff);
}

std::string market_frame() {
  std::string b(102, '\0');
  b[0] = 1;
  b[1] = 2;  // NFO
  put32(b, 2, 46989);
  put32(b, 6, 12830);  // 128.30
  put32(b, 10, 1775632923);
  put32(b, 14, 65);
  put32(b, 18, 123456);
  put32(b, 22, 12825);
  put32(b, 26, 130);
  put32(b, 30, 12835);
  put32(b, 34, 260);
  put64(b, 38, 5'000'000'000LL);
  put64(b, 46, 4'000'000'000LL);
  put32(b, 54, 12700);
  put32(b, 58, 1775632920);
  put32(b, 62, 12000);
  put32(b, 66, 13000);
  put32(b, 70, 11900);
  put32(b, 74, 11610);
  put32(b, 94, 777000);
  put32(b, 98, 770000);
  return b;
}

std::string compact_frame() {
  std::string b(42, '\0');
  b[0] = 2;  // mode byte undocumented; decoder keys on length
  b[1] = 1;
  put32(b, 2, 2885);
  put32(b, 6, 142550);
  put32(b, 10, 25);
  put32(b, 14, 1775632999);
  put32(b, 26, 4242);
  put32(b, 34, 142545);
  put32(b, 38, 142555);
  return b;
}

std::string snap_frame() {
  std::string b(166, '\0');
  b[0] = 3;
  b[1] = 2;
  put32(b, 2, 46989);
  put32(b, 6, 8);  // order count at level 1, NOT a price
  put32(b, 26, 12825);
  put32(b, 86, 12835);
  put32(b, 130, 12000);
  put32(b, 134, 13000);
  put32(b, 138, 11900);
  put32(b, 142, 11610);
  put64(b, 146, 111);
  put64(b, 154, 222);
  put32(b, 162, 999);
  return b;
}

std::string update_frame(int mode, const std::string& json) {
  std::string b(5, '\0');
  b[0] = static_cast<char>(mode);
  return b + json;
}
}  // namespace

TEST(Decode, MarketData102) {
  auto m = decode_frame(market_frame());
  auto* f = std::get_if<MarketFrame>(&m);
  ASSERT_TRUE(f);
  EXPECT_EQ(f->mode, 1);
  EXPECT_EQ(f->exchange, 2);
  EXPECT_EQ(f->tick.token, 46989);
  EXPECT_DOUBLE_EQ(f->tick.ltp, 128.30);
  EXPECT_EQ(f->tick.time, 1775632923);
  EXPECT_TRUE(f->has_ltp);
  EXPECT_EQ(f->volume, 123456);
  EXPECT_DOUBLE_EQ(f->bid, 128.25);
  EXPECT_DOUBLE_EQ(f->ask, 128.35);
  EXPECT_DOUBLE_EQ(f->open, 120.0);
  EXPECT_DOUBLE_EQ(f->high, 130.0);
  EXPECT_DOUBLE_EQ(f->low, 119.0);
  EXPECT_DOUBLE_EQ(f->close, 116.10);
  EXPECT_EQ(f->oi, 777000);
}

TEST(Decode, MarketDataFallsBackToExchangeTimestamp) {
  auto b = market_frame();
  put32(b, 10, 0);
  auto m = decode_frame(b);
  auto* f = std::get_if<MarketFrame>(&m);
  ASSERT_TRUE(f);
  EXPECT_EQ(f->tick.time, 1775632920);
}

TEST(Decode, NegativeInt32IsSigned) {
  auto b = market_frame();
  put32(b, 6, -5);
  auto m = decode_frame(b);
  EXPECT_DOUBLE_EQ(std::get<MarketFrame>(m).tick.ltp, -0.05);
}

TEST(Decode, Compact42) {
  auto m = decode_frame(compact_frame());
  auto* f = std::get_if<MarketFrame>(&m);
  ASSERT_TRUE(f);
  EXPECT_EQ(f->mode, 2);
  EXPECT_EQ(f->exchange, 1);
  EXPECT_EQ(f->tick.token, 2885);
  EXPECT_DOUBLE_EQ(f->tick.ltp, 1425.50);
  EXPECT_EQ(f->tick.time, 1775632999);
  EXPECT_EQ(f->oi, 4242);
  EXPECT_DOUBLE_EQ(f->bid, 1425.45);
  EXPECT_DOUBLE_EQ(f->ask, 1425.55);
}

TEST(Decode, Snapquote166HasNoLtp) {
  auto m = decode_frame(snap_frame());
  auto* f = std::get_if<MarketFrame>(&m);
  ASSERT_TRUE(f);
  EXPECT_EQ(f->mode, 3);
  EXPECT_FALSE(f->has_ltp);
  EXPECT_DOUBLE_EQ(f->tick.ltp, 0);  // must not read the order count as a price
  EXPECT_DOUBLE_EQ(f->bid, 128.25);
  EXPECT_DOUBLE_EQ(f->ask, 128.35);
  EXPECT_DOUBLE_EQ(f->close, 116.10);
  EXPECT_EQ(f->volume, 999);
}

TEST(Decode, ShortAndUnknownFrames) {
  EXPECT_TRUE(std::holds_alternative<DecodeError>(decode_frame("")));
  EXPECT_TRUE(std::holds_alternative<DecodeError>(decode_frame(market_frame().substr(0, 50))));
  EXPECT_TRUE(std::holds_alternative<DecodeError>(decode_frame(snap_frame().substr(0, 100))));
  EXPECT_TRUE(std::holds_alternative<DecodeError>(decode_frame(std::string(10, '\x09'))));
  EXPECT_TRUE(std::holds_alternative<DecodeError>(decode_frame(update_frame(11, "not json"))));
  EXPECT_TRUE(std::holds_alternative<DecodeError>(decode_frame(std::string(3, '\x0b'))));
}

TEST(Decode, OrderUpdateMode11) {
  auto m = decode_frame(update_frame(11, R"({"oms_order_id":"260408000062105","user_order_id":"10002",
    "order_status":"PARTIAL TRADE","exchange":"NFO","trading_symbol":"NIFTY26OCT25500CE","instrument_token":46989,
    "order_side":"BUY","order_type":"LIMIT","product":"MIS","quantity":65,"filled_quantity":30,
    "price":120.5,"average_price":120.4,"rejection_reason":"","lotsize":65,"order_entry_time":1775632923})"));
  auto* o = std::get_if<StockoOrder>(&m);
  ASSERT_TRUE(o);
  EXPECT_EQ(o->order.id, "260408000062105");
  EXPECT_EQ(o->user_order_id, "10002");
  EXPECT_EQ(o->order.status, OrderStatus::Open);
  EXPECT_EQ(o->order.filled_qty, 30);
  EXPECT_DOUBLE_EQ(o->order.avg_fill_price, 120.4);
  EXPECT_EQ(o->order.intent.instrument.token, 46989);
  EXPECT_EQ(o->order.intent.instrument.lot_size, 65);
  EXPECT_DOUBLE_EQ(o->order.intent.limit_price, 120.5);
}

TEST(Decode, TradeUpdateMode12) {
  auto m = decode_frame(update_frame(12, R"({"error":{"code":0,"message":""},"result":[
    {"oms_order_id":"O1","trade_id":"53768151","trading_symbol":"NIFTY26OCT25500CE","instrument_token":46989,
     "exchange":"NFO","order_side":"SELL","filled_quantity":65,"trade_price":120.5,"exchange_time":1791448130}]})"));
  auto* t = std::get_if<std::vector<TradeRecord>>(&m);
  ASSERT_TRUE(t);
  ASSERT_EQ(t->size(), 1u);
  EXPECT_EQ((*t)[0].trade_id, "53768151");
  EXPECT_EQ((*t)[0].fill.order_id, "O1");
  EXPECT_EQ((*t)[0].fill.side, Side::Sell);
  EXPECT_EQ((*t)[0].fill.qty, 65);
  EXPECT_DOUBLE_EQ((*t)[0].fill.price, 120.5);
  EXPECT_EQ((*t)[0].fill.time, 1791448130);
}

TEST(Decode, TradeUpdateWithErrorCodeIsError) {
  auto m = decode_frame(update_frame(12, R"({"error":{"code":7,"message":"x"},"result":[]})"));
  EXPECT_TRUE(std::holds_alternative<DecodeError>(m));
}

TEST(Builders, SubscribeUnsubscribeHeartbeat) {
  EXPECT_EQ(build_subscribe({{2, 46989}}), R"({"a":"subscribe","v":[[2,46989]],"m":"marketdata"})");
  EXPECT_EQ(build_subscribe({{2, 1}, {1, 2}}, "compact_marketdata"),
            R"({"a":"subscribe","v":[[2,1],[1,2]],"m":"compact_marketdata"})");
  EXPECT_EQ(build_unsubscribe({{2, 46989}}), R"({"a":"unsubscribe","v":[[2,46989]],"m":"marketdata"})");
  EXPECT_EQ(build_subscribe_updates("TST0001"), R"({"a":"subscribe","v":["TST0001","web"],"m":"updates"})");
  EXPECT_EQ(build_heartbeat(), R"({"a":"h","v":[],"m":""})");
  EXPECT_EQ(exchange_code("NFO"), 2);
  EXPECT_EQ(exchange_code("BFO"), 7);
  EXPECT_EQ(exchange_code("XXX"), 0);
}

TEST(Session, ConnectHeartbeatAndStaleReconnect) {
  FeedSession s;
  std::vector<std::string> out;
  EXPECT_EQ(s.poll(0, out), FeedAction::None);  // idle
  s.start(100);
  EXPECT_EQ(s.poll(100, out), FeedAction::Connect);
  EXPECT_EQ(s.poll(100, out), FeedAction::None);  // already asked
  s.on_connected(100);
  EXPECT_EQ(s.state(), FeedState::Connected);
  out.clear();
  EXPECT_EQ(s.poll(105, out), FeedAction::None);
  EXPECT_TRUE(out.empty());
  s.on_frame(108);
  EXPECT_EQ(s.poll(109.5, out), FeedAction::None);
  ASSERT_EQ(out.size(), 1u);
  EXPECT_EQ(out[0], build_heartbeat());
  out.clear();
  EXPECT_EQ(s.poll(112, out), FeedAction::None);  // 2.5 s after last heartbeat
  EXPECT_TRUE(out.empty());
  EXPECT_EQ(s.poll(139, out), FeedAction::Close);  // 31 s of silence
  EXPECT_EQ(s.state(), FeedState::Backoff);
}

TEST(Session, BackoffDoublesCapsAndResetsOnFrame) {
  FeedSession s;
  std::vector<std::string> out;
  s.start(0);
  ASSERT_EQ(s.poll(0, out), FeedAction::Connect);
  s.on_disconnected(0);  // retry at 1
  EXPECT_DOUBLE_EQ(s.next_retry_at(), 1);
  EXPECT_EQ(s.poll(0.9, out), FeedAction::None);
  ASSERT_EQ(s.poll(1.0, out), FeedAction::Connect);
  s.on_disconnected(1.0);  // delay 2
  EXPECT_DOUBLE_EQ(s.next_retry_at(), 3);
  ASSERT_EQ(s.poll(3, out), FeedAction::Connect);
  s.on_disconnected(3);  // delay 4
  EXPECT_DOUBLE_EQ(s.next_retry_at(), 7);
  double now = 7;
  for (int i = 0; i < 10; ++i) {
    ASSERT_EQ(s.poll(now, out), FeedAction::Connect);
    s.on_disconnected(now);
    now = s.next_retry_at();
  }
  EXPECT_LE(s.current_backoff(), 30);
  ASSERT_EQ(s.poll(now, out), FeedAction::Connect);
  s.on_connected(now);
  s.on_frame(now + 1);
  EXPECT_DOUBLE_EQ(s.current_backoff(), 1);
}

TEST(Session, ResubscribesEverythingAfterReconnect) {
  FeedSession s;
  s.start(0);
  std::vector<std::string> out;
  s.poll(0, out);
  EXPECT_EQ(s.subscribe_market({{2, 46989}}), "");  // not connected yet: remembered
  s.on_connected(0);
  EXPECT_EQ(s.subscribe_market({{2, 46990}}), build_subscribe({{2, 46990}}));  // immediate
  EXPECT_EQ(s.subscribe_updates("TST0001"), build_subscribe_updates("TST0001"));
  EXPECT_EQ(s.subscribe_market({{1, 2885}}, "compact_marketdata"),
            build_subscribe({{1, 2885}}, "compact_marketdata"));
  s.unsubscribe_market({{2, 46990}});
  s.on_disconnected(5);
  s.poll(6, out);
  auto resub = s.on_connected(6);
  ASSERT_EQ(resub.size(), 3u);
  EXPECT_NE(std::find(resub.begin(), resub.end(), build_subscribe({{2, 46989}})), resub.end());
  EXPECT_NE(std::find(resub.begin(), resub.end(), build_subscribe({{1, 2885}}, "compact_marketdata")), resub.end());
  EXPECT_NE(std::find(resub.begin(), resub.end(), build_subscribe_updates("TST0001")), resub.end());
}

TEST(Session, StopPreventsReconnect) {
  FeedSession s;
  std::vector<std::string> out;
  s.start(0);
  s.poll(0, out);
  s.on_connected(0);
  s.stop();
  s.on_disconnected(1);
  EXPECT_EQ(s.state(), FeedState::Idle);
  EXPECT_EQ(s.poll(100, out), FeedAction::None);
}
