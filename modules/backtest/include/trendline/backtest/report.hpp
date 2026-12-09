#pragma once
#include <string>

#include "trendline/backtest/backtester.hpp"

namespace trendline::backtest {

std::string format_metrics_table(const BacktestResult& r, const std::string& title);
std::string format_comparison(const GuardComparison& c);

}  // namespace trendline::backtest
