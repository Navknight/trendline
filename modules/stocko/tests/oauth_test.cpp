#include <gtest/gtest.h>

#include "trendline/stocko/oauth.hpp"

using namespace trendline::stocko;

namespace {
StockoConfig cfg() {
  StockoConfig c;
  c.oauth_client_id = "cid";
  c.oauth_client_secret = "sec";
  c.redirect_uri = "https://app.example.com/callback";
  return c;
}
}  // namespace

TEST(Base64, Rfc4648Vectors) {
  EXPECT_EQ(base64_encode(""), "");
  EXPECT_EQ(base64_encode("f"), "Zg==");
  EXPECT_EQ(base64_encode("fo"), "Zm8=");
  EXPECT_EQ(base64_encode("foo"), "Zm9v");
  EXPECT_EQ(base64_encode("foobar"), "Zm9vYmFy");
}

TEST(UrlEncode, ReservedChars) {
  EXPECT_EQ(url_encode("https://a.b/c d"), "https%3A%2F%2Fa.b%2Fc%20d");
  EXPECT_EQ(url_encode("A-z_0.9~"), "A-z_0.9~");
}

TEST(Oauth, AuthorizeUrlMatchesDocs) {
  EXPECT_EQ(build_authorize_url(cfg(), "3unq"),
            "https://api.stocko.in/oauth2/auth?client_id=cid&redirect_uri=https%3A%2F%2Fapp.example.com%2Fcallback"
            "&response_type=code&scope=orders%20holdings&state=3unq");
}

TEST(Oauth, TokenRequestIsBasicAuthForm) {
  auto r = build_token_request(cfg(), "CODE 1");
  EXPECT_EQ(r.method, "POST");
  EXPECT_EQ(r.url, "https://api.stocko.in/oauth2/token");
  bool basic = false, form = false;
  for (auto& [k, v] : r.headers) {
    if (k == "Authorization") basic = v == "Basic " + base64_encode("cid:sec");
    if (k == "Content-Type") form = v == "application/x-www-form-urlencoded";
  }
  EXPECT_TRUE(basic);
  EXPECT_TRUE(form);
  EXPECT_EQ(r.body,
            "grant_type=authorization_code&code=CODE%201&redirect_uri=https%3A%2F%2Fapp.example.com%2Fcallback");
}

TEST(Oauth, ParseTokenResponse) {
  auto t = parse_token_response({200, R"({"access_token":"T","token_type":"bearer","expires_in":43199,"scope":"orders"})", ""});
  ASSERT_TRUE(t.ok);
  EXPECT_EQ(t.access_token, "T");
  EXPECT_EQ(t.expires_in, 43199);
  EXPECT_EQ(t.scope, "orders");
}

TEST(Oauth, ParseTokenFailures) {
  EXPECT_FALSE(parse_token_response({400, R"({"error":"invalid_grant","error_description":"code used"})", ""}).ok);
  auto t = parse_token_response({400, R"({"error":"invalid_grant","error_description":"code used"})", ""});
  EXPECT_NE(t.error.find("code used"), std::string::npos);
  EXPECT_FALSE(parse_token_response({200, "<html>", ""}).ok);
  EXPECT_FALSE(parse_token_response({0, "", "timeout"}).ok);
  EXPECT_FALSE(parse_token_response({200, R"({"access_token":""})", ""}).ok);
}

// 2026-04-08 07:22:03 UTC (12:52 IST); next 03:00 IST = 2026-04-09 03:00 IST = 1775683800
TEST(Expiry, NextThreeAmIst) {
  EXPECT_EQ(next_expiry_ist(1775632923), 1775683800);
  // issued 02:59:59 IST -> expires 1 s later, same night
  EXPECT_EQ(next_expiry_ist(1775597399), 1775597400);
  // issued exactly at 03:00 IST -> next day
  EXPECT_EQ(next_expiry_ist(1775597400), 1775597400 + 86400);
  // issued just after IST midnight -> same night's 03:00
  EXPECT_EQ(next_expiry_ist(1775597400 + 86400 - 3 * 3600 + 60), 1775597400 + 86400);
}

TEST(TokenStore, ValidityAndNeedsLogin) {
  TokenStore s;
  EXPECT_TRUE(s.needs_login(1775632923));  // empty
  s.set("T", 1775632923);
  EXPECT_TRUE(s.is_valid(1775632923 + 100));
  EXPECT_TRUE(s.is_valid(1775683799));
  EXPECT_FALSE(s.is_valid(1775683800));
  EXPECT_TRUE(s.needs_login(1775683800));
  s.invalidate();
  EXPECT_TRUE(s.needs_login(1775632924));
}

TEST(TokenStore, ExpiresInCanShortenButNotExtend) {
  TokenStore s;
  s.set("T", 1775632923, 60);
  EXPECT_FALSE(s.is_valid(1775632923 + 61));
  s.set("T", 1775632923, 10'000'000);
  EXPECT_EQ(s.expires_at(), 1775683800);
}
