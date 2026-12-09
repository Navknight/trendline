#include <cstdio>
#include <fstream>

#include "fixture.hpp"

using namespace tlsrv;

TEST(ServerAuth, RejectsMissingAndWrongToken) {
  Fixture f;
  auto r = f.req("GET", "/api/state");
  r.authorization = "";
  EXPECT_EQ(f.api.handle(r).status, 401);
  r.authorization = "Bearer wrong";
  EXPECT_EQ(f.api.handle(r).status, 401);
  r.authorization = "Bearer tok12";  // prefix of the real token
  EXPECT_EQ(f.api.handle(r).status, 401);
  r.authorization = "Bearer tok123";
  EXPECT_EQ(f.api.handle(r).status, 200);
}

TEST(ServerAuth, RejectsForeignHostAndOrigin) {
  Fixture f;
  for (const char* host : {"evil.com", "evil.com:8765", "127.0.0.1.evil.com", "127.0.0.1:9999", "192.168.1.5:8765", ""}) {
    auto r = f.req("GET", "/api/state");
    r.host = host;
    EXPECT_EQ(f.api.handle(r).status, 403) << host;
  }
  for (const char* host : {"127.0.0.1:8765", "localhost:8765", "[::1]:8765", "localhost"}) {
    auto r = f.req("GET", "/api/state");
    r.host = host;
    EXPECT_EQ(f.api.handle(r).status, 200) << host;
  }
  auto r = f.req("GET", "/api/state");
  r.origin = "http://evil.com";
  EXPECT_EQ(f.api.handle(r).status, 403);
  r.origin = "https://127.0.0.1:8765";
  EXPECT_EQ(f.api.handle(r).status, 403);
  r.origin = "http://localhost:8765";
  EXPECT_EQ(f.api.handle(r).status, 200);
}

TEST(ServerAuth, PostNeedsJsonContentType) {
  Fixture f;
  auto r = f.req("POST", "/api/flatten");
  r.content_type = "text/plain";
  EXPECT_EQ(f.api.handle(r).status, 415);
}

TEST(ServerRouting, UnknownAndWrongMethod) {
  Fixture f;
  int st = 0;
  f.call("GET", "/api/nope", "", &st);
  EXPECT_EQ(st, 404);
  f.call("GET", "/api/order", "", &st);
  EXPECT_EQ(st, 405);
}

TEST(ServerState, InitialState) {
  Fixture f;
  auto s = f.call("GET", "/api/state").as_object();
  EXPECT_EQ(s["status"].as_string(), "ok");
  EXPECT_DOUBLE_EQ(s["day_pnl"].to_number<double>(), 0);
  EXPECT_DOUBLE_EQ(s["floor"].to_number<double>(), -15000);
  EXPECT_FALSE(s["lock"].at("locked").as_bool());
  EXPECT_EQ(s["positions"].as_array().size(), 0u);
}

TEST(ServerOrder, PlacesAndValidates) {
  Fixture f;
  f.tick(1, 100, f.now);
  int st = 0;
  auto r = f.call("POST", "/api/order", Fixture::order(1, "BUY", 2, 100), &st);
  EXPECT_EQ(st, 200);
  EXPECT_TRUE(r.at("placed").as_bool());
  auto s = f.call("GET", "/api/state").as_object();
  ASSERT_EQ(s["positions"].as_array().size(), 1u);
  EXPECT_EQ(s["positions"].as_array()[0].at("net_qty").to_number<int>(), 150);
  EXPECT_EQ(s["trades_today"].to_number<int>(), 1);

  f.call("POST", "/api/order", Fixture::order(1, "BUY", 0, 100), &st);
  EXPECT_EQ(st, 400);
  f.call("POST", "/api/order", Fixture::order(1, "BUY", 1000, 100), &st);
  EXPECT_EQ(st, 400);
  f.call("POST", "/api/order", Fixture::order(99, "BUY", 1, 100), &st);
  EXPECT_EQ(st, 400);
  f.call("POST", "/api/order", Fixture::order(1, "HOLD", 1, 100), &st);
  EXPECT_EQ(st, 400);
  f.call("POST", "/api/order", Fixture::order(1, "BUY", 1, -5), &st);
  EXPECT_EQ(st, 400);
  f.call("POST", "/api/order", Fixture::order(1, "BUY", 1, 500), &st);  // fat finger vs ltp 100
  EXPECT_EQ(st, 400);
  f.call("POST", "/api/order", "not json", &st);
  EXPECT_EQ(st, 400);
}

TEST(ServerFlatten, ClosesEverythingEvenWhenLocked) {
  Fixture f;
  f.make_locked();
  auto s = f.call("GET", "/api/state").as_object();
  ASSERT_TRUE(s["lock"].at("locked").as_bool());
  int st = 0;
  auto r = f.call("POST", "/api/flatten", "{}", &st);
  EXPECT_EQ(st, 200);
  EXPECT_EQ(r.at("closed").to_number<int>(), 1);
  EXPECT_EQ(r.at("failed").to_number<int>(), 0);
  EXPECT_EQ(f.call("GET", "/api/state").at("positions").as_array().size(), 0u);
  // short positions too
  Fixture g;
  g.tick(3, 100, g.now);
  g.call("POST", "/api/order", Fixture::order(3, "SELL", 1, 100));
  EXPECT_EQ(g.call("POST", "/api/flatten", "{}").at("closed").to_number<int>(), 1);
  EXPECT_EQ(g.broker.positions()[0].net_qty, 0);
}

TEST(ServerOverride, FullFlow) {
  Fixture f;
  int st = 0;
  f.call("POST", "/api/override/request", "{\"reason\":\"x\"}", &st);
  EXPECT_EQ(st, 409);  // not locked

  f.make_locked();
  auto s = f.call("GET", "/api/state").as_object();
  EXPECT_EQ(s["status"].as_string(), "locked");
  EXPECT_EQ(s["lock"].at("kind").as_string(), "profit_protection");
  EXPECT_DOUBLE_EQ(s["lock"].at("peak_at_lock").to_number<double>(), 12000);
  EXPECT_DOUBLE_EQ(s["lock"].at("pnl_at_lock").to_number<double>(), 7500);
  EXPECT_EQ(s["lock"].at("remaining").to_number<int>(), 600);
  f.now += 100;
  EXPECT_EQ(f.call("GET", "/api/state").at("lock").at("remaining").to_number<int>(), 500);

  // reason required
  f.call("POST", "/api/override/request", "{\"reason\":\"   \"}", &st);
  EXPECT_EQ(st, 400);
  f.call("POST", "/api/override/request", "{}", &st);
  EXPECT_EQ(st, 400);
  auto o = f.call("POST", "/api/override/request", "{\"reason\":\"reversal setup\"}", &st);
  EXPECT_EQ(st, 200);
  EXPECT_TRUE(o.at("requested").as_bool());
  EXPECT_FALSE(o.at("ready").as_bool());
  EXPECT_EQ(o.at("ready_in").to_number<int>(), 120);
  f.call("POST", "/api/override/request", "{\"reason\":\"again\"}", &st);
  EXPECT_EQ(st, 409);

  // a new entry during the wait is blocked
  f.now += 60;
  auto blocked = f.call("POST", "/api/order", Fixture::order(2, "BUY", 1, 70));
  EXPECT_FALSE(blocked.at("allowed").as_bool());
  EXPECT_EQ(f.call("GET", "/api/override/status").at("ready_in").to_number<int>(), 60);

  // after the wait the entry goes through and the lock clears
  f.now += 61;
  EXPECT_TRUE(f.call("GET", "/api/override/status").at("ready").as_bool());
  f.tick(2, 70, f.now);
  auto ok = f.call("POST", "/api/order", Fixture::order(2, "BUY", 1, 70));
  EXPECT_TRUE(ok.at("allowed").as_bool());
  auto after = f.call("GET", "/api/state").as_object();
  EXPECT_FALSE(after["lock"].at("locked").as_bool());
  EXPECT_EQ(after["overrides_used"].to_number<int>(), 1);

  auto j = f.call("GET", "/api/journal").as_object();
  ASSERT_EQ(j["overrides"].as_array().size(), 1u);
  EXPECT_EQ(j["overrides"].as_array()[0].at("reason").as_string(), "reversal setup");
}

TEST(ServerConfig, ValidationBounds) {
  Fixture f;
  int st = 0;
  auto c = f.call("GET", "/api/config", "", &st).as_object();
  EXPECT_EQ(st, 200);
  EXPECT_DOUBLE_EQ(c["config"].at("max_daily_loss").to_number<double>(), 15000);
  EXPECT_TRUE(c["bounds"].as_object().contains("max_giveback_fraction"));

  for (const char* bad : {"{\"max_giveback_fraction\":0.99}", "{\"max_giveback_fraction\":0}", "{\"max_daily_loss\":-5}",
                          "{\"max_trades_per_day\":0}", "{\"max_trades_per_day\":2.5}", "{\"cooldown_seconds\":5}",
                          "{\"override_wait_seconds\":0}", "{\"max_daily_loss\":\"lots\"}", "{\"bogus\":1}", "[1]",
                          "garbage"}) {
    f.call("PUT", "/api/config", bad, &st);
    EXPECT_EQ(st, 400) << bad;
  }
  EXPECT_DOUBLE_EQ(f.call("GET", "/api/config").at("config").at("max_daily_loss").to_number<double>(), 15000);
}

TEST(ServerConfig, AppliesOnCleanSlateAndPersists) {
  const std::string path = "server_cfg_test.json";
  std::remove(path.c_str());
  {
    Fixture f(path);
    int st = 0;
    auto r = f.call("PUT", "/api/config", "{\"max_daily_loss\":8000,\"max_trades_per_day\":3}", &st);
    EXPECT_EQ(st, 200);
    EXPECT_FALSE(r.at("pending").as_bool());
    EXPECT_DOUBLE_EQ(f.call("GET", "/api/state").at("floor").to_number<double>(), -8000);
  }
  RiskConfig c;
  ASSERT_TRUE(load_config_file(path, c));
  EXPECT_DOUBLE_EQ(c.max_daily_loss, 8000);
  EXPECT_EQ(c.max_trades_per_day, 3);
  std::remove(path.c_str());
}

TEST(ServerConfig, ChangeDuringCooldownIsDeferredNotALoophole) {
  Fixture f;
  f.make_locked();
  int st = 0;
  auto r = f.call("PUT", "/api/config", "{\"max_daily_loss\":99999}", &st);
  EXPECT_EQ(st, 200);
  EXPECT_TRUE(r.at("pending").as_bool());
  EXPECT_TRUE(f.call("GET", "/api/state").at("lock").at("locked").as_bool());  // lock survives
  EXPECT_DOUBLE_EQ(f.call("GET", "/api/config").at("active").at("max_daily_loss").to_number<double>(), 15000);
}

TEST(ServerJournal, PeakVsCloseAndBlocks) {
  Fixture f;
  f.make_locked();
  f.tick(2, 5, f.now);
  f.call("POST", "/api/order", Fixture::order(2, "BUY", 1, 5));  // blocked
  f.call("POST", "/api/flatten", "{}");
  auto j = f.call("GET", "/api/journal").as_object();
  auto s = j["summary"].as_object();
  EXPECT_DOUBLE_EQ(s["peak"].to_number<double>(), 12000);
  EXPECT_DOUBLE_EQ(s["close"].to_number<double>(), 7500);
  EXPECT_DOUBLE_EQ(s["money_left_on_table"].to_number<double>(), 4500);
  EXPECT_EQ(s["blocks"].to_number<int>(), 1);
  EXPECT_GE(j["timeline"].as_array().size(), 4u);
}
