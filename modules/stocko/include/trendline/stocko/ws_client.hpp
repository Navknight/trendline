#pragma once
// Boost.Beast websocket wrapper (thread + FeedSession). Not unit tested (needs a
// network); all logic that matters lives in feed.hpp.
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "trendline/stocko/feed.hpp"

namespace trendline::stocko {

class BeastWsClient {
 public:
  using FrameHandler = std::function<void(std::string_view)>;
  // token_provider is called on every (re)connect so a fresh token is used; return
  // "" to signal needs_login (the client then stops reconnecting).
  BeastWsClient(std::string ws_url, std::function<std::string()> token_provider,
                FrameHandler on_frame, FeedSessionConfig cfg = {});
  ~BeastWsClient();

  void start();
  void stop();
  void subscribe_market(const std::vector<std::pair<int, std::int64_t>>& et,
                        const std::string& mode = "marketdata");
  void subscribe_updates(const std::string& client_id);

 private:
  void run();
  bool connect_and_pump();  // returns false if it should not retry (needs login)

  std::string url_;
  std::function<std::string()> token_;
  FrameHandler on_frame_;
  std::mutex mu_;
  FeedSession session_;
  std::atomic<bool> running_{false};
  std::thread thread_;
  std::vector<std::string> pending_out_;
};

}  // namespace trendline::stocko
