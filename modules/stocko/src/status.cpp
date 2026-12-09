#include "trendline/stocko/status.hpp"

#include <cctype>

namespace trendline::stocko {

std::string canonical_status(const std::string& raw) {
  std::string out;
  for (unsigned char c : raw)
    if (std::isalnum(c)) out.push_back(static_cast<char>(std::toupper(c)));
  return out;
}

std::optional<OrderStatus> try_normalize_status(const std::string& raw) {
  const std::string s = canonical_status(raw);
  if (s == "COMPLETE" || s == "COMPLETED") return OrderStatus::Filled;
  if (s == "CANCELLED" || s == "CANCELED" || s == "CANCONFIRMED" || s == "AMOCANCELCONFIRMED" ||
      s == "CANCELLEDAFTERMARKETORDER")
    return OrderStatus::Cancelled;
  if (s == "REJECTED") return OrderStatus::Rejected;
  // Still working (incl. refused modify/cancel requests: the order itself lives on).
  for (const char* open : {"OPEN", "OPENPENDING", "TRIGGERPENDING", "CONFIRMED", "NEWORDER",
                           "VALIDATIONPENDING", "MODORDER", "MODIFIED", "MODCONFIRMED",
                           "NOTMODIFIED", "MODREJECTED", "CANORDER", "CANREJECTED", "PARTIALTRADE",
                           "PARTIALLYFILLED", "AMOREQRECEIVED", "AMOREQCONFIRMED", "AMOREQMODIFIED",
                           "AMONEWCONFIRMED", "AMOMODIFYCONFIRMED", "AFTERMARKETORDERREQRECEIVED",
                           "MODIFYAFTERMARKETORDERREQRECEIVED"})
    if (s == open) return OrderStatus::Open;
  return std::nullopt;
}

OrderStatus normalize_status(const std::string& raw) {
  return try_normalize_status(raw).value_or(OrderStatus::Open);
}

}  // namespace trendline::stocko
