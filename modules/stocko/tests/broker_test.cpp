#include <gtest/gtest.h>

#include <boost/json.hpp>

#include "trendline/stocko/broker.hpp"

using namespace trendline;
using namespace trendline::stocko;
namespace json = boost::json;

namespace {
constexpr Seconds kNow = 1775632923;  // 2026-04-08 12:52 IST

struct Env {
  FakeHttpClient http;
  double mono = 1000;
  Seconds wall = kNow;
  std::vector<double> sleeps;
  StockoConfig cfg;
  std::unique_ptr<StockoBroker> b;

  explicit Env(bool with_token = true) {
    cfg.account_id = "TST0001";
    cfg.oauth_client_id = "cid";
    cfg.oauth_client_secret = "sec";
    cfg.redirect_uri = "https://app/cb";
    Clocks c;
    c.mono = [this] { return mono; };
    c.wall = [this] { return wall; };
    c.sleep = [this](double s) {
      sleeps.push_back(s);
      mono += s;
    };
    b = std::make_unique<StockoBroker>(cfg, http, c);
    if (with_token) b->set_access_token("SECRET-TOKEN", kNow);
  }
};

OrderIntent intent(int qty = 65, double px = 120.5) {
  OrderIntent o;
  o.instrument = {"NIFTY26OCT25500CE", 46989, 65, 0, 25500, OptionType::Call};
  o.side = Side::Buy;
  o.qty = qty;
  o.limit_price = px;
  return o;
}

HttpResponse ok_place(const std::string& oms = "OMS1") {
  return {200, R"({"status":"success","message":"Order placed successfully","data":{"oms_order_id":")" + oms +
                   R"(","user_order_id":1}})", ""};
}
std::string book_with(const std::string& uid, const std::string& oms) {
  return R"({"status":"success","data":{"orders":[{"oms_order_id":")" + oms + R"(","user_order_id":")" + uid +
         R"(","order_status":"open","instrument_token":"46989","order_side":"BUY","quantity":65,"price":"120.50",
         "exchange":"NFO","lot_size":65,"exchange_order_id":"E1","product":"MIS","trading_symbol":"NIFTY26OCT25500CE"}]}})";
}
const char* kEmptyBook = R"({"status":"success","data":{"orders":[]}})";

std::string header(const HttpRequest& r, const std::string& k) {
  for (auto& [n, v] : r.headers)
    if (n == k) return v;
  return "";
}
}  // namespace

TEST(Place, HappyPathSendsBearerAndBody) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders", {ok_place("OMS9")});
  auto r = e.b->place_order(intent(), kNow);
  ASSERT_TRUE(r.ok) << r.error;
  EXPECT_EQ(r.order_id, "OMS9");
  auto q = e.http.requests().at(0);
  EXPECT_EQ(q.method, "POST");
  EXPECT_EQ(q.url, "https://api.stocko.in/api/v1/orders");
  EXPECT_EQ(header(q, "Authorization"), "Bearer SECRET-TOKEN");
  auto body = json::parse(q.body).as_object();
  EXPECT_EQ(body.at("order_type").as_string(), "LIMIT");
  EXPECT_EQ(body.at("client_id").as_string(), "TST0001");
}

TEST(Place, UserOrderIdsIncrease) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders", {ok_place()});
  e.b->place_order(intent(), kNow);
  e.b->place_order(intent(), kNow);
  auto rq = e.http.requests();
  EXPECT_EQ(json::parse(rq[1].body).as_object().at("user_order_id").as_int64(),
            json::parse(rq[0].body).as_object().at("user_order_id").as_int64() + 1);
}

TEST(Place, RejectsMarketLotTickWithoutNetwork) {
  Env e;
  auto m = intent();
  m.type = OrderType::Market;
  EXPECT_FALSE(e.b->place_order(m, kNow).ok);
  EXPECT_FALSE(e.b->place_order(intent(66), kNow).ok);
  EXPECT_FALSE(e.b->place_order(intent(65, 120.52), kNow).ok);
  EXPECT_TRUE(e.http.requests().empty());
}

TEST(Place, NeedsLoginWhenNoTokenOrExpired) {
  Env e(false);
  auto r = e.b->place_order(intent(), kNow);
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(r.error, "needs_login");
  EXPECT_TRUE(e.http.requests().empty());

  Env e2;
  EXPECT_FALSE(e2.b->needs_login(kNow + 3600));
  EXPECT_TRUE(e2.b->needs_login(1775683800));  // 03:00 IST next day
  EXPECT_EQ(e2.b->place_order(intent(), 1775683800).error, "needs_login");
}

TEST(Place, Http401InvalidatesTokenAndSurfacesNeedsLogin) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders", {{401, R"({"status":"error","error_code":40000,"message":"Request Unauthorised"})", ""}});
  auto r = e.b->place_order(intent(), kNow);
  EXPECT_EQ(r.error, "needs_login");
  EXPECT_TRUE(e.b->needs_login(kNow));
  EXPECT_EQ(e.http.count("POST", "/orders"), 1);
}

TEST(Place, StaticIp40300NoRetry) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders",
                   {{403, R"({"status":"error","error_code":40300,"message":"Contact admin, as you are not allowed"})", ""}});
  auto r = e.b->place_order(intent(), kNow);
  EXPECT_FALSE(r.ok);
  EXPECT_NE(r.error.find("static IP"), std::string::npos);
  EXPECT_EQ(e.http.count("POST", "/api/v1/orders"), 1);
  EXPECT_EQ(e.http.count("GET", "/api/v1/orders"), 0);
}

TEST(Place, BusinessRejectionNoRetry) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders", {{400, R"({"status":"error","error_code":45000,"message":"RMS: margin"})", ""}});
  auto r = e.b->place_order(intent(), kNow);
  EXPECT_FALSE(r.ok);
  EXPECT_NE(r.error.find("RMS: margin"), std::string::npos);
  EXPECT_EQ(e.http.count("POST", "/api/v1/orders"), 1);
}

TEST(Place, RateLimited429BacksOffAndRetries) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders", {{429, "", ""}, {429, "", ""}, ok_place("OMS2")});
  auto r = e.b->place_order(intent(), kNow);
  ASSERT_TRUE(r.ok) << r.error;
  EXPECT_EQ(e.http.count("POST", "/api/v1/orders"), 3);
  ASSERT_EQ(e.sleeps.size(), 2u);
  EXPECT_DOUBLE_EQ(e.sleeps[0], 1);
  EXPECT_DOUBLE_EQ(e.sleeps[1], 2);
  EXPECT_EQ(e.http.count("GET", "/api/v1/orders"), 0);  // 429 means not processed: no lookup needed
}

TEST(Place, TimeoutThenOrderFoundDoesNotResend) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders", {timeout_response()});
  // user_order_id starts at 100000 (config default)
  e.http.add_route("GET", "type=pending", {{200, book_with("100000", "OMS-FOUND"), ""}});
  e.http.add_route("GET", "type=completed", {{200, kEmptyBook, ""}});
  auto r = e.b->place_order(intent(), kNow);
  ASSERT_TRUE(r.ok) << r.error;
  EXPECT_EQ(r.order_id, "OMS-FOUND");
  EXPECT_EQ(e.http.count("POST", "/api/v1/orders"), 1);  // no double order
}

TEST(Place, FiveXxThenFoundInCompletedBookDoesNotResend) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders", {{502, "bad gateway", ""}});
  e.http.add_route("GET", "type=pending", {{200, kEmptyBook, ""}});
  e.http.add_route("GET", "type=completed", {{200, book_with("100000", "OMS-C"), ""}});
  auto r = e.b->place_order(intent(), kNow);
  ASSERT_TRUE(r.ok);
  EXPECT_EQ(r.order_id, "OMS-C");
  EXPECT_EQ(e.http.count("POST", "/api/v1/orders"), 1);
}

TEST(Place, TimeoutThenAbsentResendsWithSameUserOrderId) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders", {timeout_response(), ok_place("OMS-2")});
  e.http.add_route("GET", "type=pending", {{200, kEmptyBook, ""}});
  e.http.add_route("GET", "type=completed", {{200, kEmptyBook, ""}});
  auto r = e.b->place_order(intent(), kNow);
  ASSERT_TRUE(r.ok) << r.error;
  EXPECT_EQ(r.order_id, "OMS-2");
  auto posts = std::vector<HttpRequest>();
  for (auto& q : e.http.requests())
    if (q.method == "POST") posts.push_back(q);
  ASSERT_EQ(posts.size(), 2u);
  EXPECT_EQ(posts[0].body, posts[1].body);  // identical user_order_id
}

TEST(Place, LookupFailureAfterTimeoutDoesNotResend) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders", {timeout_response(), ok_place()});
  e.http.add_route("GET", "/api/v1/orders", {timeout_response()});
  auto r = e.b->place_order(intent(), kNow);
  EXPECT_FALSE(r.ok);
  EXPECT_NE(r.error.find("unknown"), std::string::npos);
  EXPECT_EQ(e.http.count("POST", "/api/v1/orders"), 1);
}

TEST(Place, RetriesExhaustedStopsResending) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders", {{500, "{}", ""}});
  e.http.add_route("GET", "/api/v1/orders", {{200, kEmptyBook, ""}});
  auto r = e.b->place_order(intent(), kNow);
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(e.http.count("POST", "/api/v1/orders"), e.cfg.max_place_attempts);
}

TEST(Place, EmptyOmsIdIsNotAnOrder) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders", {{200, R"({"status":"success","data":{"oms_order_id":""}})", ""}});
  EXPECT_FALSE(e.b->place_order(intent(), kNow).ok);
}

TEST(Place, LimiterSpacesOutOrdersAtTenPerSecond) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders", {ok_place()});
  const double t0 = e.mono;
  for (int i = 0; i < 25; ++i) ASSERT_TRUE(e.b->place_order(intent(), kNow).ok);
  // 10 burst, then 15 more at 0.1 s each
  EXPECT_NEAR(e.mono - t0, 1.5, 1e-6);
  EXPECT_EQ(e.sleeps.size(), 15u);
}

TEST(Cancel, SendsDeleteWithClientId) {
  Env e;
  e.http.add_route("DELETE", "/api/v1/orders/OMS1", {{200, R"({"status":"success","data":{"oms_order_id":"OMS1"}})", ""}});
  EXPECT_TRUE(e.b->cancel_order("OMS1", kNow));
  auto q = e.http.requests().at(0);
  EXPECT_EQ(q.url, "https://api.stocko.in/api/v1/orders/OMS1?client_id=TST0001");
}

TEST(Cancel, FailureReported) {
  Env e;
  e.http.add_route("DELETE", "/api/v1/orders/", {{400, R"({"status":"error","error_code":45000,"message":"already complete"})", ""}});
  EXPECT_FALSE(e.b->cancel_order("OMS1", kNow));
  EXPECT_NE(e.b->last_error().find("already complete"), std::string::npos);
  EXPECT_EQ(e.http.count("DELETE", "/api/v1/orders/"), 1);
}

TEST(Cancel, RetriesOn5xxThen200) {
  Env e;
  e.http.add_route("DELETE", "/api/v1/orders/", {{503, "", ""}, {200, R"({"status":"success","data":{}})", ""}});
  EXPECT_TRUE(e.b->cancel_order("OMS1", kNow));
  EXPECT_EQ(e.http.count("DELETE", "/api/v1/orders/"), 2);
}

TEST(Books, OrderBookMergesPendingAndCompleted) {
  Env e;
  e.http.add_route("GET", "type=pending", {{200, book_with("1", "A"), ""}});
  e.http.add_route("GET", "type=completed", {{200, book_with("2", "B"), ""}});
  auto ob = e.b->order_book();
  ASSERT_EQ(ob.size(), 2u);
  EXPECT_EQ(ob[0].id, "A");
  EXPECT_EQ(ob[1].id, "B");
  EXPECT_NE(e.http.requests()[0].url.find("client_id=TST0001"), std::string::npos);
}

TEST(Books, PositionsFundsTrades) {
  Env e;
  e.http.add_route("GET", "/api/v1/positions", {{200, R"({"status":"success","data":[{"trading_symbol":"A","instrument_token":1,
    "net_quantity":65,"average_buy_price":100,"ltp":110,"realized_mtm":0,"lotsize":65}]})", ""}});
  e.http.add_route("GET", "/api/v1/funds/view", {{200, R"({"status":"success","data":{"values":[["Available","25000.00"],["Margin Used","7832.50"]]}})", ""}});
  e.http.add_route("GET", "/api/v1/trades", {{200, R"({"status":"success","data":{"trades":[{"oms_order_id":"O","trade_number":"1","instrument_token":1,"order_side":"BUY","trade_price":100,"trade_quantity":65,"trade_time":5}]}})", ""}});
  auto p = e.b->positions();
  ASSERT_EQ(p.size(), 1u);
  EXPECT_EQ(p[0].net_qty, 65);
  auto f = e.b->funds();
  EXPECT_DOUBLE_EQ(f.available, 25000);
  EXPECT_DOUBLE_EQ(f.used_margin, 7832.5);
  auto t = e.b->trade_book();
  ASSERT_EQ(t.size(), 1u);
  EXPECT_EQ(t[0].qty, 65);
  EXPECT_NE(e.http.requests()[0].url.find("type=live"), std::string::npos);
  EXPECT_NE(e.http.requests()[1].url.find("type=all"), std::string::npos);
}

TEST(Books, GetRetriesOn429ThenSucceeds) {
  Env e;
  e.http.add_route("GET", "/api/v1/funds/view",
                   {{429, "", ""}, {200, R"({"status":"success","data":{"values":[["Available","5"]]}})", ""}});
  EXPECT_DOUBLE_EQ(e.b->funds().available, 5);
  ASSERT_EQ(e.sleeps.size(), 1u);
  EXPECT_DOUBLE_EQ(e.sleeps[0], 1);
}

TEST(Books, GetGivesUpAfterMaxAttempts) {
  Env e;
  e.http.add_route("GET", "/api/v1/funds/view", {{503, "", ""}});
  EXPECT_DOUBLE_EQ(e.b->funds().available, 0);
  EXPECT_EQ(e.http.count("GET", "/funds/view"), e.cfg.max_get_attempts);
  EXPECT_NE(e.b->last_error().find("funds"), std::string::npos);
}

TEST(Books, NoTokenMeansNoCalls) {
  Env e(false);
  EXPECT_TRUE(e.b->positions().empty());
  EXPECT_TRUE(e.b->order_book().empty());
  EXPECT_TRUE(e.http.requests().empty());
}

TEST(Modify, FindsOrderAndPutsNewValues) {
  Env e;
  e.http.add_route("GET", "type=pending", {{200, book_with("7", "OMS1"), ""}});
  e.http.add_route("GET", "type=completed", {{200, kEmptyBook, ""}});
  e.http.add_route("PUT", "/api/v1/orders", {{200, R"({"status":"success","data":{"oms_order_id":["OMS1"]}})", ""}});
  auto r = e.b->modify_order("OMS1", 130, 118.75, kNow);
  ASSERT_TRUE(r.ok) << r.error;
  EXPECT_EQ(e.http.count("PUT", "/api/v1/orders"), 1);
  auto put = e.http.requests().back();
  auto o = json::parse(put.body).as_object();
  EXPECT_EQ(o.at("quantity").as_string(), "130");
  EXPECT_EQ(o.at("price").as_string(), "118.75");
  EXPECT_EQ(o.at("exchange_order_id").as_string(), "E1");
}

TEST(Modify, ValidatesAndHandlesMissingOrder) {
  Env e;
  e.http.add_route("GET", "type=pending", {{200, book_with("7", "OMS1"), ""}});
  e.http.add_route("GET", "type=completed", {{200, kEmptyBook, ""}});
  EXPECT_FALSE(e.b->modify_order("OMS1", 66, 118.75, kNow).ok);
  EXPECT_FALSE(e.b->modify_order("NOPE", 65, 118.75, kNow).ok);
  EXPECT_EQ(e.http.count("PUT", "/api/v1/orders"), 0);
}

TEST(Login, AuthorizeUrlAndCodeExchange) {
  Env e(false);
  EXPECT_NE(e.b->authorize_url("st").find("state=st"), std::string::npos);
  e.http.add_route("POST", "/oauth2/token", {{200, R"({"access_token":"NEW","token_type":"bearer","expires_in":43199,"scope":"orders"})", ""}});
  EXPECT_TRUE(e.b->needs_login(kNow));
  std::string err;
  ASSERT_TRUE(e.b->login_with_code("CODE", &err)) << err;
  EXPECT_FALSE(e.b->needs_login(kNow + 10));
  e.http.add_route("POST", "/api/v1/orders", {ok_place()});
  ASSERT_TRUE(e.b->place_order(intent(), kNow).ok);
  EXPECT_EQ(header(e.http.requests().back(), "Authorization"), "Bearer NEW");
}

TEST(Login, FailedExchangeLeavesNeedsLogin) {
  Env e(false);
  e.http.add_route("POST", "/oauth2/token", {{400, R"({"error":"invalid_grant"})", ""}});
  std::string err;
  EXPECT_FALSE(e.b->login_with_code("BAD", &err));
  EXPECT_FALSE(err.empty());
  EXPECT_TRUE(e.b->needs_login(kNow));
}

TEST(Secrets, TokenNeverInErrorsOrLastError) {
  Env e;
  e.http.add_route("POST", "/api/v1/orders", {{500, "{}", ""}});
  e.http.add_route("GET", "/api/v1/orders", {{500, "{}", ""}});
  auto r = e.b->place_order(intent(), kNow);
  EXPECT_EQ(r.error.find("SECRET-TOKEN"), std::string::npos);
  EXPECT_EQ(e.b->last_error().find("SECRET-TOKEN"), std::string::npos);
}

// ---- feed hook ----
namespace {
std::string frame12(const std::string& trade_id) {
  std::string b(5, '\0');
  b[0] = 12;
  return b + R"({"error":{"code":0,"message":""},"result":[{"oms_order_id":"O1","trade_id":")" + trade_id +
         R"(","instrument_token":46989,"order_side":"BUY","filled_quantity":65,"trade_price":120.5,"exchange_time":9}]})";
}
}  // namespace

TEST(FeedHook, TicksAndDedupedFillsReachSubscribers) {
  Env e;
  std::vector<Tick> ticks;
  std::vector<Fill> fills;
  e.b->subscribe_ticks([&](const Tick& t) { ticks.push_back(t); });
  e.b->subscribe_fills([&](const Fill& f) { fills.push_back(f); });

  std::string m(102, '\0');
  m[0] = 1;
  m[1] = 2;
  m[2] = 0; m[3] = 0; m[4] = static_cast<char>(0xB7); m[5] = static_cast<char>(0x8D);  // 46989
  m[8] = 0x32; m[9] = 0x3E;                                                           // 12862 -> 128.62
  e.b->handle_frame(m);
  ASSERT_EQ(ticks.size(), 1u);
  EXPECT_EQ(ticks[0].token, 46989);
  EXPECT_DOUBLE_EQ(ticks[0].ltp, 128.62);

  e.b->handle_frame(frame12("T1"));
  e.b->handle_frame(frame12("T1"));  // duplicate delivery
  e.b->handle_frame(frame12("T2"));
  ASSERT_EQ(fills.size(), 2u);
  EXPECT_EQ(fills[0].order_id, "O1");
  EXPECT_EQ(fills[0].qty, 65);

  e.b->handle_frame("junk");  // must not throw or call back
  EXPECT_EQ(ticks.size(), 1u);
}

TEST(FeedHook, SnapquoteProducesNoTick) {
  Env e;
  int n = 0;
  e.b->subscribe_ticks([&](const Tick&) { ++n; });
  std::string s(166, '\0');
  s[0] = 3;
  s[1] = 2;
  e.b->handle_frame(s);
  EXPECT_EQ(n, 0);
}
