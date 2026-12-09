#include "trendline/stocko/ws_client.hpp"

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/beast/websocket/ssl.hpp>
#include <openssl/ssl.h>
#ifdef _WIN32
#include <winsock2.h>
#else
#include <poll.h>
#endif

#include <chrono>

#include "trendline/stocko/http.hpp"
#include "trendline/stocko/oauth.hpp"

namespace trendline::stocko {
namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
namespace ssl = net::ssl;

namespace {
double mono_now() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}
}  // namespace

BeastWsClient::BeastWsClient(std::string ws_url, std::function<std::string()> token_provider,
                             FrameHandler on_frame, FeedSessionConfig cfg)
    : url_(std::move(ws_url)), token_(std::move(token_provider)), on_frame_(std::move(on_frame)), session_(cfg) {}

BeastWsClient::~BeastWsClient() { stop(); }

void BeastWsClient::start() {
  if (running_.exchange(true)) return;
  {
    std::lock_guard<std::mutex> lk(mu_);
    session_.start(mono_now());
  }
  thread_ = std::thread([this] { run(); });
}

void BeastWsClient::stop() {
  running_ = false;
  if (thread_.joinable()) thread_.join();
  std::lock_guard<std::mutex> lk(mu_);
  session_.stop();
}

void BeastWsClient::subscribe_market(const std::vector<std::pair<int, std::int64_t>>& et, const std::string& mode) {
  std::lock_guard<std::mutex> lk(mu_);
  auto m = session_.subscribe_market(et, mode);
  if (!m.empty()) pending_out_.push_back(std::move(m));
}

void BeastWsClient::subscribe_updates(const std::string& client_id) {
  std::lock_guard<std::mutex> lk(mu_);
  auto m = session_.subscribe_updates(client_id);
  if (!m.empty()) pending_out_.push_back(std::move(m));
}

void BeastWsClient::run() {
  while (running_) {
    FeedAction act;
    std::vector<std::string> out;
    {
      std::lock_guard<std::mutex> lk(mu_);
      act = session_.poll(mono_now(), out);
    }
    if (act == FeedAction::Connect) {
      if (!connect_and_pump()) break;  // needs login: stop reconnecting
    } else {
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
  }
  running_ = false;
}

bool BeastWsClient::connect_and_pump() {
  const std::string token = token_();
  if (token.empty()) return false;  // needs_login
  ParsedUrl u = parse_url(std::string("https://") + url_.substr(url_.find("://") + 3));
  if (!u.ok) return false;
  try {
    net::io_context ioc;
    ssl::context ctx(ssl::context::tls_client);
    ctx.set_default_verify_paths();
    ctx.set_verify_mode(ssl::verify_peer);
    net::ip::tcp::resolver resolver(ioc);
    websocket::stream<ssl::stream<net::ip::tcp::socket>> ws(ioc, ctx);
    auto& tls = ws.next_layer();
    auto& sock = tls.next_layer();
    net::connect(sock, resolver.resolve(u.host, u.port));
    SSL_set_tlsext_host_name(tls.native_handle(), u.host.c_str());
    tls.set_verify_callback(ssl::host_name_verification(u.host));
    tls.handshake(ssl::stream_base::client);
    // The token travels only in the query string, as the API requires; never logged.
    ws.handshake(u.host, u.target + "?token=" + url_encode(token));

    std::vector<std::string> resub;
    {
      std::lock_guard<std::mutex> lk(mu_);
      resub = session_.on_connected(mono_now());
    }
    for (const auto& m : resub) ws.write(net::buffer(m));

    while (running_) {
      std::vector<std::string> out;
      FeedAction act;
      {
        std::lock_guard<std::mutex> lk(mu_);
        act = session_.poll(mono_now(), out);
        out.insert(out.end(), pending_out_.begin(), pending_out_.end());
        pending_out_.clear();
      }
      for (const auto& m : out) ws.write(net::buffer(m));
      if (act == FeedAction::Close) return true;  // session already in Backoff

      // Wait up to 500 ms for readable data (also honour bytes buffered inside TLS).
#ifdef _WIN32
      WSAPOLLFD pfd{sock.native_handle(), POLLIN, 0};
      if (SSL_pending(tls.native_handle()) == 0 && ::WSAPoll(&pfd, 1, 500) <= 0) continue;
#else
      pollfd pfd{sock.native_handle(), POLLIN, 0};
      if (SSL_pending(tls.native_handle()) == 0 && ::poll(&pfd, 1, 500) <= 0) continue;
#endif
      beast::flat_buffer buf;
      ws.read(buf);
      {
        std::lock_guard<std::mutex> lk(mu_);
        session_.on_frame(mono_now());
      }
      if (ws.got_binary() && on_frame_)
        on_frame_(std::string_view(static_cast<const char*>(buf.data().data()), buf.size()));
    }
    beast::error_code ec;
    ws.close(websocket::close_code::normal, ec);
  } catch (const std::exception&) {
    // fall through to backoff
  }
  std::lock_guard<std::mutex> lk(mu_);
  session_.on_disconnected(mono_now());
  return true;
}

}  // namespace trendline::stocko
