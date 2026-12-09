#include <gtest/gtest.h>

#include "trendline/stocko/api.hpp"

using namespace trendline;
using namespace trendline::stocko;
namespace json = boost::json;

namespace {
OrderIntent intent(int qty = 65, double px = 120.5) {
  OrderIntent o;
  o.instrument = {"NIFTY26OCT25500CE", 46989, 65, 0, 25500, OptionType::Call};
  o.side = Side::Buy;
  o.qty = qty;
  o.limit_price = px;
  return o;
}
const char* kOrderBook = R"({"status":"success","message":"","data":{"orders":[
 {"oms_order_id":"260408000066143","exchange_order_id":"1100000068311168","user_order_id":"10002",
  "order_status":"open","trading_symbol":"IDEA-EQ","instrument_token":"14366","exchange":"NSE",
  "order_side":"BUY","order_type":"LIMIT","product":"CNC","quantity":1,"filled_quantity":0,
  "price":"8.17","average_price":"0.00","rejection_reason":"--","order_entry_time":1775632923,"lot_size":1},
 {"oms_order_id":"2","user_order_id":"10003","order_status":"COMPLETED","trading_symbol":"X","instrument_token":"5",
  "exchange":"NFO","order_side":"SELL","order_type":"LIMIT","product":"MIS","quantity":65,"filled_quantity":65,
  "price":"100.00","average_price":"0.00","average_trade_price":"101.25","rejection_reason":"--","lot_size":65},
 {"oms_order_id":"3","user_order_id":"10004","order_status":"rejected","instrument_token":"5","order_side":"BUY",
  "quantity":65,"price":"1","rejection_reason":"RMS:Margin Exceeds"}]}})";
}  // namespace

TEST(Envelope, StatusSuccess) {
  auto r = parse_response({200, R"({"status":"success","message":"ok","data":{"a":1}})", ""});
  EXPECT_TRUE(r.ok);
  EXPECT_EQ(classify(r), ErrorKind::None);
  EXPECT_EQ(r.data.as_object().at("a").as_int64(), 1);
}

TEST(Envelope, ErrorResultShape) {
  auto ok = parse_response({200, R"({"error":{"code":0,"message":""},"result":[1]})", ""});
  EXPECT_TRUE(ok.ok);
  EXPECT_TRUE(ok.data.is_array());
  auto bad = parse_response({200, R"({"error":{"code":5,"message":"nope"},"result":null})", ""});
  EXPECT_FALSE(bad.ok);
  EXPECT_EQ(bad.error_code, 5);
  EXPECT_EQ(bad.message, "nope");
}

TEST(Envelope, ErrorCodesClassified) {
  EXPECT_EQ(classify(parse_response({403, R"({"status":"error","error_code":40300,"message":"Contact admin"})", ""})),
            ErrorKind::StaticIp);
  EXPECT_EQ(classify(parse_response({429, "", ""})), ErrorKind::RateLimited);
  EXPECT_EQ(classify(parse_response({503, "bad gateway", ""})), ErrorKind::Server);
  EXPECT_EQ(classify(parse_response({500, R"({"status":"error","error_code":45010,"message":"x"})", ""})),
            ErrorKind::Server);
  EXPECT_EQ(classify(parse_response({401, R"({"status":"error","error_code":40000,"message":"x"})", ""})),
            ErrorKind::Auth);
  EXPECT_EQ(classify(parse_response({400, R"({"status":"error","error_code":44000,"message":"`product` is invalid"})", ""})),
            ErrorKind::Client);
  EXPECT_EQ(classify(parse_response({0, "", "timeout"})), ErrorKind::Transport);
  EXPECT_EQ(classify(parse_response({200, "garbage", ""})), ErrorKind::Server);  // 2xx but unreadable: unknown outcome
  // 400 with no error_code (Quotes style) is still a failure
  auto r = parse_response({400, R"({"status":"error","message":"bad"})", ""});
  EXPECT_FALSE(r.ok);
}

TEST(Envelope, StatusSuccessWithHttpErrorIsFailure) {
  EXPECT_FALSE(parse_response({500, R"({"status":"success"})", ""}).ok);
}

TEST(Describe, StaticIpMessageIsActionable) {
  auto r = parse_response({403, R"({"status":"error","error_code":40300,"message":"Contact admin"})", ""});
  EXPECT_NE(describe(r).find("static IP"), std::string::npos);
}

TEST(Place, ParseSuccessAndEmptyId) {
  auto r = parse_response({200, R"({"status":"success","data":{"oms_order_id":"260408000062105","user_order_id":10002}})", ""});
  auto ids = parse_place(r);
  ASSERT_TRUE(ids);
  EXPECT_EQ(ids->oms_order_id, "260408000062105");
  EXPECT_EQ(ids->user_order_id, "10002");
  EXPECT_FALSE(parse_place(parse_response({200, R"({"status":"success","data":{"oms_order_id":""}})", ""})));
}

TEST(Place, BodyMatchesDocs) {
  auto body = json::parse(build_place_body(intent(), "NFO", "TST0001", 10002, "WEB", ""));
  auto& o = body.as_object();
  EXPECT_EQ(o.at("client_id").as_string(), "TST0001");
  EXPECT_EQ(o.at("exchange").as_string(), "NFO");
  EXPECT_EQ(o.at("instrument_token").as_int64(), 46989);
  EXPECT_EQ(o.at("order_side").as_string(), "BUY");
  EXPECT_EQ(o.at("order_type").as_string(), "LIMIT");
  EXPECT_EQ(o.at("product").as_string(), "MIS");
  EXPECT_EQ(o.at("quantity").as_int64(), 65);
  EXPECT_DOUBLE_EQ(o.at("price").as_double(), 120.5);
  EXPECT_EQ(o.at("validity").as_string(), "DAY");
  EXPECT_EQ(o.at("user_order_id").as_int64(), 10002);
  EXPECT_FALSE(o.contains("oauth_algo_id"));
  auto with_algo = json::parse(build_place_body(intent(), "NFO", "T", 1, "WEB", "ALGO1"));
  EXPECT_EQ(with_algo.as_object().at("oauth_algo_id").as_string(), "ALGO1");
}

TEST(Place, NormalProductMapsToNrml) {
  auto in = intent();
  in.product = Product::Normal;
  in.side = Side::Sell;
  auto o = json::parse(build_place_body(in, "NFO", "T", 1, "WEB", "")).as_object();
  EXPECT_EQ(o.at("product").as_string(), "NRML");
  EXPECT_EQ(o.at("order_side").as_string(), "SELL");
}

TEST(Validate, AcceptsGood) { EXPECT_EQ(validate_intent(intent(), 0.05), ""); }

TEST(Validate, RejectsMarket) {
  auto in = intent();
  in.type = OrderType::Market;
  EXPECT_NE(validate_intent(in, 0.05).find("MARKET"), std::string::npos);
}

TEST(Validate, LotMultiple) {
  EXPECT_NE(validate_intent(intent(66), 0.05), "");
  EXPECT_EQ(validate_intent(intent(130), 0.05), "");
  EXPECT_NE(validate_intent(intent(0), 0.05), "");
  EXPECT_NE(validate_intent(intent(-65), 0.05), "");
}

TEST(Validate, TickMultiple) {
  EXPECT_EQ(validate_intent(intent(65, 120.55), 0.05), "");
  EXPECT_EQ(validate_intent(intent(65, 0.05), 0.05), "");
  EXPECT_NE(validate_intent(intent(65, 120.52), 0.05), "");
  EXPECT_NE(validate_intent(intent(65, 0), 0.05), "");
  EXPECT_NE(validate_intent(intent(65, -1), 0.05), "");
  EXPECT_EQ(validate_intent(intent(65, 120.52), 0.01), "");
}

TEST(OrderBook, ParsesStringTypedFields) {
  auto orders = parse_orders(parse_response({200, kOrderBook, ""}));
  ASSERT_EQ(orders.size(), 3u);
  const auto& a = orders[0];
  EXPECT_EQ(a.order.id, "260408000066143");
  EXPECT_EQ(a.user_order_id, "10002");
  EXPECT_EQ(a.exchange_order_id, "1100000068311168");
  EXPECT_EQ(a.exchange, "NSE");
  EXPECT_EQ(a.order.intent.instrument.token, 14366);
  EXPECT_EQ(a.order.intent.instrument.symbol, "IDEA-EQ");
  EXPECT_DOUBLE_EQ(a.order.intent.limit_price, 8.17);
  EXPECT_EQ(a.order.status, OrderStatus::Open);
  EXPECT_EQ(a.order.reject_reason, "");  // "--" means none
  EXPECT_EQ(a.order.placed_at, 1775632923);
  EXPECT_EQ(a.order.intent.product, Product::Normal);  // CNC
  const auto& b = orders[1];
  EXPECT_EQ(b.order.status, OrderStatus::Filled);
  EXPECT_EQ(b.order.intent.side, Side::Sell);
  EXPECT_EQ(b.order.intent.product, Product::Intraday);
  EXPECT_EQ(b.order.filled_qty, 65);
  EXPECT_DOUBLE_EQ(b.order.avg_fill_price, 101.25);  // falls back to average_trade_price
  EXPECT_EQ(b.order.intent.instrument.lot_size, 65);
  EXPECT_EQ(orders[2].order.status, OrderStatus::Rejected);
  EXPECT_EQ(orders[2].order.reject_reason, "RMS:Margin Exceeds");
}

TEST(OrderBook, ErrorOrEmptyGivesNothing) {
  EXPECT_TRUE(parse_orders(parse_response({401, R"({"status":"error","error_code":40000})", ""})).empty());
  EXPECT_TRUE(parse_orders(parse_response({200, R"({"status":"success","data":{"orders":[]}})", ""})).empty());
}

TEST(Trades, ParseRestTrades) {
  auto t = parse_trades(parse_response({200, R"({"status":"success","data":{"trades":[
    {"oms_order_id":"O1","trade_number":"501","trading_symbol":"RELIANCE-EQ","instrument_token":2885,
     "order_side":"SELL","trade_price":1425.5,"trade_quantity":3,"trade_time":1587210656}]}})", ""}));
  ASSERT_EQ(t.size(), 1u);
  EXPECT_EQ(t[0].trade_id, "501");
  EXPECT_EQ(t[0].fill.order_id, "O1");
  EXPECT_EQ(t[0].fill.side, Side::Sell);
  EXPECT_EQ(t[0].fill.qty, 3);
  EXPECT_DOUBLE_EQ(t[0].fill.price, 1425.5);
  EXPECT_EQ(t[0].fill.time, 1587210656);
  EXPECT_EQ(t[0].fill.instrument.token, 2885);
}

TEST(Positions, LongShortAndFlat) {
  auto p = parse_positions(parse_response({200, R"({"status":"success","data":[
   {"trading_symbol":"A","instrument_token":1,"net_quantity":65,"average_buy_price":120.5,"average_sell_price":0,
    "ltp":128.3,"realized_mtm":10.5,"lotsize":65},
   {"trading_symbol":"B","instrument_token":2,"net_quantity":-130,"average_buy_price":0,"average_sell_price":90.25,
    "ltp":80,"realized_mtm":-5,"lotsize":65},
   {"trading_symbol":"C","instrument_token":3,"net_quantity":0,"average_buy_price":50,"average_sell_price":55,
    "ltp":60,"realized_mtm":325,"lotsize":65}]})", ""}));
  ASSERT_EQ(p.size(), 3u);
  EXPECT_EQ(p[0].net_qty, 65);
  EXPECT_DOUBLE_EQ(p[0].avg_price, 120.5);
  EXPECT_DOUBLE_EQ(p[0].last_price, 128.3);
  EXPECT_DOUBLE_EQ(p[0].realised, 10.5);
  EXPECT_EQ(p[0].instrument.lot_size, 65);
  EXPECT_EQ(p[1].net_qty, -130);
  EXPECT_DOUBLE_EQ(p[1].avg_price, 90.25);
  EXPECT_EQ(p[2].net_qty, 0);
  EXPECT_DOUBLE_EQ(p[2].avg_price, 0);
  EXPECT_DOUBLE_EQ(p[2].realised, 325);
}

TEST(Funds, ReadsByLabelNotPosition) {
  auto f = parse_funds(parse_response({200, R"({"status":"success","data":{"headers":["Description","EQUITY1-ALL","COMMODITY-ALL"],
   "values":[["Cash Margin","32832.50","0.00"],["margin used","7832.50","100.00"],["AVAILABLE","25000.00","5.5"]]}})", ""}));
  ASSERT_TRUE(f);
  EXPECT_DOUBLE_EQ(f->available, 25005.5);
  EXPECT_DOUBLE_EQ(f->used_margin, 7932.5);
}

TEST(Funds, MissingRowsIsNullopt) {
  EXPECT_FALSE(parse_funds(parse_response({200, R"({"status":"success","data":{"values":[["Pay In","0"]]}})", ""})));
  EXPECT_FALSE(parse_funds(parse_response({401, R"({"status":"error","error_code":40000})", ""})));
}

TEST(Modify, BodyUsesStringsAndExistingIds) {
  auto orders = parse_orders(parse_response({200, kOrderBook, ""}));
  auto o = json::parse(build_modify_body(orders[0], 5, 8.2, "TST0001", "WEB")).as_object();
  EXPECT_EQ(o.at("oms_order_id").as_string(), "260408000066143");
  EXPECT_EQ(o.at("exchange_order_id").as_string(), "1100000068311168");
  EXPECT_EQ(o.at("quantity").as_string(), "5");
  EXPECT_EQ(o.at("price").as_string(), "8.20");
  EXPECT_EQ(o.at("user_order_id").as_string(), "10002");
  EXPECT_EQ(o.at("execution_type").as_string(), "REGULAR");
  EXPECT_EQ(o.at("product").as_string(), "NRML");
}
