#pragma once
#include <optional>
#include <string>

#include "trendline/types.hpp"

namespace trendline::stocko {

// Upper-cases and strips every non-alphanumeric char: "Partial Trade",
// "PARTIAL_TRADE", "partial-trade" all become "PARTIALTRADE".
std::string canonical_status(const std::string& raw);

// nullopt for statuses we do not know. MODREJECTED / CANREJECTED mean a modify or
// cancel was refused and the order itself is still working, so they map to Open.
std::optional<OrderStatus> try_normalize_status(const std::string& raw);
// Unknown statuses are treated as Open (still working), the conservative choice.
OrderStatus normalize_status(const std::string& raw);

}  // namespace trendline::stocko
