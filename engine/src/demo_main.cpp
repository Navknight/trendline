// Replays a scripted trading day through the pipeline and prints every decision.
#include <cstdio>

#include "trendline/event_log.hpp"
#include "trendline/order_pipeline.hpp"
#include "trendline/paper_broker.hpp"
#include "trendline/pnl_tracker.hpp"

using namespace trendline;

static Instrument opt(const char* sym, std::int64_t tok) {
  return {sym, tok, 75, 0, 24500, OptionType::Call};
}

static void show(const char* what, Seconds t, const SubmitResult& r) {
  std::printf("[t=%4lld] %-28s -> %s%s%s\n", static_cast<long long>(t), what,
              r.decision.allowed ? "ALLOWED" : "BLOCKED", r.decision.reason.empty() ? "" : "  ",
              r.decision.reason.c_str());
}

int main(int argc, char** argv) {
  PaperBroker broker;
  RiskGate gate;
  PnlTracker pnl(broker, gate);
  InMemoryEventLog mem;
  JsonlFileLogger file(argc > 1 ? argv[1] : "trendline_demo.jsonl");
  struct Tee : IEventLog {
    IEventLog &a, &b;
    Tee(IEventLog& x, IEventLog& y) : a(x), b(y) {}
    void append(const Event& e) override { a.append(e); b.append(e); }
  } log(mem, file);
  OrderPipeline pipe(gate, broker, log);

  const Instrument ce = opt("NIFTY24500CE", 1), ce2 = opt("NIFTY24600CE", 2);
  auto tick = [&](Seconds t, double px, std::int64_t tok = 1) {
    broker.feed_tick({tok, px, t});
    std::printf("[t=%4lld] tick %-6.2f  day P&L %9.2f  peak %9.2f  floor %9.2f%s\n",
                static_cast<long long>(t), px, pnl.day_pnl(), gate.peak_pnl(), gate.floor(),
                gate.locked(t) ? "  LOCKED" : "");
  };

  tick(0, 100);
  show("BUY 75 @100", 1, pipe.submit({ce, Side::Buy, 75, 100, OrderType::Limit, Product::Intraday, false, "demo"}, 1));
  tick(60, 180);
  tick(120, 260);  // +12k unrealised
  tick(180, 200);  // giveback below the floor
  tick(190, 5, 2);
  show("BUY other strike (entry)", 200, pipe.submit({ce2, Side::Buy, 75, 5, OrderType::Limit, Product::Intraday, false, "demo"}, 200));
  show("SELL 75 (exit)", 210, pipe.submit({ce, Side::Sell, 75, 195, OrderType::Limit, Product::Intraday, false, "demo"}, 210));
  pipe.request_override("setup looks valid", 220);
  show("BUY (override still waiting)", 300, pipe.submit({ce2, Side::Buy, 75, 5, OrderType::Limit, Product::Intraday, false, "demo"}, 300));
  show("BUY (override wait over)", 345, pipe.submit({ce2, Side::Buy, 75, 5, OrderType::Limit, Product::Intraday, false, "demo"}, 345));
  show("MARKET order", 350, pipe.submit({ce2, Side::Buy, 75, 0, OrderType::Market, Product::Intraday, false, "demo"}, 350));
  std::printf("\n%zu events logged; overrides used: %d\n", mem.events().size(), gate.overrides_used());
  return 0;
}
