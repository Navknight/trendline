// Starts the real server on an ephemeral port in-process and talks to it over TCP.
#include <boost/asio.hpp>
#include <boost/beast.hpp>

#include "fixture.hpp"
#include "trendline/server/http_server.hpp"

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using namespace tlsrv;

namespace {
struct Reply {
  int status;
  std::string body;
};

Reply fetch(int port, const std::string& method, const std::string& target, const std::string& token,
            const std::string& host = "", const std::string& body = "") {
  net::io_context ioc;
  beast::tcp_stream s(ioc);
  s.connect(tcp::endpoint(net::ip::make_address("127.0.0.1"), static_cast<unsigned short>(port)));
  http::request<http::string_body> req{http::string_to_verb(method), target, 11};
  req.set(http::field::host, host.empty() ? "127.0.0.1:" + std::to_string(port) : host);
  if (!token.empty()) req.set(http::field::authorization, "Bearer " + token);
  if (!body.empty()) {
    req.set(http::field::content_type, "application/json");
    req.body() = body;
    req.prepare_payload();
  }
  http::write(s, req);
  beast::flat_buffer buf;
  http::response<http::string_body> res;
  http::read(s, buf, res);
  return {static_cast<int>(res.result_int()), res.body()};
}
}  // namespace

TEST(ServerSmoke, EndToEndOverSockets) {
  Fixture f;
  f.api.set_port(0);
  trendline::server::Server srv(f.api, TL_UI_DIR);
  std::string err;
  ASSERT_TRUE(srv.start(0, &err)) << err;
  const int port = srv.port();
  ASSERT_GT(port, 0);

  auto page = fetch(port, "GET", "/", "");
  EXPECT_EQ(page.status, 200);
  EXPECT_NE(page.body.find("<html"), std::string::npos);
  EXPECT_EQ(fetch(port, "GET", "/../CMakeLists.txt", "").status, 404);
  EXPECT_EQ(fetch(port, "GET", "/", "", "evil.com").status, 403);

  EXPECT_EQ(fetch(port, "GET", "/api/state", "").status, 401);
  EXPECT_EQ(fetch(port, "GET", "/api/state", "nope").status, 401);
  EXPECT_EQ(fetch(port, "GET", "/api/state", f.token, "evil.com").status, 403);
  auto st = fetch(port, "GET", "/api/state", f.token);
  ASSERT_EQ(st.status, 200);
  EXPECT_EQ(json::parse(st.body).at("status").as_string(), "ok");

  f.tick(1, 100, f.now);
  auto ord = fetch(port, "POST", "/api/order", f.token, "", Fixture::order(1, "BUY", 1, 100));
  EXPECT_EQ(ord.status, 200);
  EXPECT_TRUE(json::parse(ord.body).at("placed").as_bool());
  auto fl = fetch(port, "POST", "/api/flatten", f.token, "", "{}");
  EXPECT_EQ(json::parse(fl.body).at("closed").to_number<int>(), 1);

  // WebSocket: token required, first message is the state, later changes are pushed.
  {
    net::io_context ioc;
    beast::websocket::stream<beast::tcp_stream> ws(ioc);
    ws.next_layer().connect(tcp::endpoint(net::ip::make_address("127.0.0.1"), static_cast<unsigned short>(port)));
    ws.handshake("127.0.0.1:" + std::to_string(port), "/ws?token=" + f.token);
    beast::flat_buffer b;
    ws.read(b);
    EXPECT_EQ(json::parse(beast::buffers_to_string(b.data())).at("status").as_string(), "ok");
    f.tick(1, 101, f.now + 1);  // triggers a push
    b.clear();
    ws.read(b);
    EXPECT_NO_THROW(json::parse(beast::buffers_to_string(b.data())));
  }
  {
    net::io_context ioc;
    beast::websocket::stream<beast::tcp_stream> ws(ioc);
    ws.next_layer().connect(tcp::endpoint(net::ip::make_address("127.0.0.1"), static_cast<unsigned short>(port)));
    EXPECT_THROW(ws.handshake("127.0.0.1:" + std::to_string(port), "/ws?token=wrong"), boost::system::system_error);
  }
  srv.stop();
}
