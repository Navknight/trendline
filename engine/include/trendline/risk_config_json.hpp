#pragma once
// RiskConfig <-> JSON (flat object, keys are the RiskConfig field names).
// Missing keys keep their defaults; unknown keys, wrong types and invalid values are
// rejected with a RiskConfigError whose message names the offending key.
#include <stdexcept>
#include <string>
#include <vector>

#include "trendline/risk_gate.hpp"

namespace trendline {

class RiskConfigError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Returns one message per problem; empty means valid.
std::vector<std::string> validate_risk_config(const RiskConfig& cfg);

RiskConfig risk_config_from_json(const std::string& json);          // throws RiskConfigError
std::string risk_config_to_json(const RiskConfig& cfg);             // pretty-printed
RiskConfig load_risk_config(const std::string& path);               // throws RiskConfigError
void save_risk_config(const RiskConfig& cfg, const std::string& path);  // throws RiskConfigError

}  // namespace trendline
