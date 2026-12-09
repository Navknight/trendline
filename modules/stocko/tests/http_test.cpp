#include <gtest/gtest.h>

#include "trendline/stocko/config.hpp"
#include "trendline/stocko/http.hpp"

using namespace trendline::stocko;

TEST(ParseUrl, HttpsDefaultPortAndQuery) {
  auto u = parse_url("https://api.stocko.in/api/v1/orders?type=pending&client_id=X");
  ASSERT_TRUE(u.ok);
  EXPECT_TRUE(u.tls);
  EXPECT_EQ(u.host, "api.stocko.in");
  EXPECT_EQ(u.port, "443");
  EXPECT_EQ(u.target, "/api/v1/orders?type=pending&client_id=X");
}

TEST(ParseUrl, ExplicitPortHttpAndBarePath) {
  auto u = parse_url("http://localhost:8080");
  ASSERT_TRUE(u.ok);
  EXPECT_FALSE(u.tls);
  EXPECT_EQ(u.port, "8080");
  EXPECT_EQ(u.target, "/");
  EXPECT_EQ(parse_url("http://h?x=1").target, "/?x=1");
}

TEST(ParseUrl, RejectsGarbage) {
  EXPECT_FALSE(parse_url("ftp://x").ok);
  EXPECT_FALSE(parse_url("https://").ok);
}

TEST(Redact, MasksSecrets) {
  Headers h{{"Authorization", "Bearer abc"}, {"token", "Bearer abc"}, {"Accept", "x"}};
  auto r = redact_headers(h);
  EXPECT_EQ(r[0].second, "***");
  EXPECT_EQ(r[1].second, "***");
  EXPECT_EQ(r[2].second, "x");
}

TEST(FakeHttp, RoutesConsumeInOrderAndLastRepeats) {
  FakeHttpClient f;
  f.add_route("GET", "/a", {{200, "one", ""}, {500, "two", ""}});
  HttpRequest q{"GET", "https://h/a?x", {}, "", 1000};
  EXPECT_EQ(f.request(q).body, "one");
  EXPECT_EQ(f.request(q).body, "two");
  EXPECT_EQ(f.request(q).body, "two");
  EXPECT_EQ(f.count("GET", "/a"), 3);
  q.method = "POST";
  EXPECT_EQ(f.request(q).status, 404);
}

TEST(Config, FromEnvUsesInjectedGetterAndTrimsSlash) {
  EnvGetter g = [](const std::string& k) -> std::string {
    if (k == "STOCKO_BASE_URL") return "https://alphaapi.sasonline.in/";
    if (k == "STOCKO_ACCOUNT_ID") return "TST0001";
    if (k == "STOCKO_ACCESS_TOKEN") return "tok";
    return "";
  };
  auto c = config_from_env(g);
  EXPECT_EQ(c.rest_base, "https://alphaapi.sasonline.in");
  EXPECT_EQ(c.account_id, "TST0001");
  EXPECT_EQ(c.access_token, "tok");
  EXPECT_EQ(c.ws_url, "wss://api.stocko.in/ws/v1/feeds");  // default kept
  EXPECT_TRUE(c.oauth_client_secret.empty());               // never defaulted
}
