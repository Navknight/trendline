// trendline_app: local risk-guard server + web UI. Usage:
//   trendline_app [--demo] [--port N] [--ui DIR] [--journal FILE] [--config FILE] [--open]
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>

#include "trendline/order_pipeline.hpp"
#include "trendline/paper_broker.hpp"
#include "trendline/pnl_tracker.hpp"
#include "trendline/server/api.hpp"
#include "trendline/server/demo_feed.hpp"
#include "trendline/server/http_server.hpp"

using namespace trendline;
using namespace trendline::server;

static std::atomic<bool> g_stop{false};
static void on_signal(int) { g_stop = true; }

namespace {
struct Tee : IEventLog {
  IEventLog &a, &b;
  Tee(IEventLog& x, IEventLog& y) : a(x), b(y) {}
  void append(const Event& e) override { a.append(e); b.append(e); }
};
}  // namespace

int main(int argc, char** argv) {
  bool demo = false, open_browser = false;
  int port = 8765;
  std::string ui, journal = "trendline_journal.jsonl", cfg_path = "trendline_config.json";
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--demo") demo = true;
    else if (a == "--open") open_browser = true;
    else if (a == "--port") port = std::atoi(next().c_str());
    else if (a == "--ui") ui = next();
    else if (a == "--journal") journal = next();
    else if (a == "--config") cfg_path = next();
    else { std::fprintf(stderr, "Unknown option %s\n", a.c_str()); return 2; }
  }
  if (ui.empty()) {
    const auto exe_ui = std::filesystem::absolute(argv[0]).parent_path() / "ui";
    ui = std::filesystem::exists(exe_ui / "index.html") ? exe_ui.string() : std::string(TL_UI_DIR);
  }

  RiskConfig cfg;
  load_config_file(cfg_path, cfg);

  // Only IBroker is used by the server; swap PaperBroker for a real adapter here later.
  PaperBroker paper;
  IBroker& broker = paper;
  RiskGate gate(cfg);
  PnlTracker pnl(broker, gate);
  InMemoryEventLog mem;
  JsonlFileLogger file(journal);
  Tee tee(mem, file);
  OrderPipeline pipe(gate, broker, tee);

  Api::Options opt;
  opt.token = random_token();
  opt.config_path = cfg_path;
  opt.instruments = demo_instruments();
  opt.demo = demo;
  Api api(broker, gate, pipe, pnl, mem, cfg, opt);
  Server server(api, ui);
  std::string err;
  if (!server.start(port, &err)) {
    std::fprintf(stderr, "Could not start on 127.0.0.1:%d: %s\n", port, err.c_str());
    return 1;
  }
  DemoFeed feed(api, paper, demo_instruments());
  if (demo) feed.start(1000);

  const std::string url = "http://127.0.0.1:" + std::to_string(server.port()) + "/#token=" + opt.token;
  std::printf("Trendline is running%s.\nOpen this link in your browser (keep it private):\n\n  %s\n\n"
              "Press Ctrl+C to stop.\n", demo ? " in DEMO mode (simulated prices)" : "", url.c_str());
  std::fflush(stdout);
  if (open_browser) {
#ifdef _WIN32
    std::system(("start \"\" \"" + url + "\"").c_str());
#else
    std::system(("xdg-open '" + url + "' >/dev/null 2>&1 &").c_str());
#endif
  }

  std::signal(SIGINT, on_signal);
  std::signal(SIGTERM, on_signal);
  while (!g_stop) std::this_thread::sleep_for(std::chrono::milliseconds(200));
  feed.stop();
  server.stop();
  return 0;
}
