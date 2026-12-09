#pragma once
#include <string>

#include "trendline/broker.hpp"
#include "trendline/event_log.hpp"
#include "trendline/risk_gate.hpp"

namespace trendline {

struct SubmitResult {
  Decision decision;          // the gate's verdict (or a pre-check rejection)
  std::string order_id;       // set only if the broker accepted the order
  std::string broker_error;   // set if allowed by the gate but rejected by the broker
};

// intent -> validation -> RiskGate::check -> IBroker. Every decision is logged.
class OrderPipeline {
 public:
  OrderPipeline(RiskGate& gate, IBroker& broker, IEventLog& log)
      : gate_(gate), broker_(broker), log_(log) {}

  // reduces_position is derived from broker positions (an opposite-side order no
  // larger than the open position); the caller-supplied flag is ignored so entries
  // cannot be mislabelled as exits.
  SubmitResult submit(OrderIntent intent, Seconds now);
  bool cancel(const std::string& order_id, Seconds now);
  bool request_override(const std::string& reason, Seconds now);

 private:
  bool is_reducing(const OrderIntent& intent) const;

  RiskGate& gate_;
  IBroker& broker_;
  IEventLog& log_;
};

}  // namespace trendline
