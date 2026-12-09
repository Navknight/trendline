# Backtesting module: strategy plugins, bars/indicators, CSV replay, metrics,
# CLI and replay-throughput benchmark. Depends only on trendline_engine.
if(NOT DEFINED TL_WARNINGS)
  set(TL_WARNINGS $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic>)
endif()

add_library(trendline_backtest
  src/bars.cpp
  src/data.cpp
  src/strategy.cpp
  src/strategies.cpp
  src/metrics.cpp
  src/backtester.cpp
  src/report.cpp)
target_include_directories(trendline_backtest PUBLIC include)
target_link_libraries(trendline_backtest PUBLIC trendline_engine)
target_compile_options(trendline_backtest PRIVATE ${TL_WARNINGS})

add_executable(trendline_backtest_cli src/cli_main.cpp)
target_link_libraries(trendline_backtest_cli PRIVATE trendline_backtest)
target_compile_options(trendline_backtest_cli PRIVATE ${TL_WARNINGS})

add_executable(trendline_backtest_bench src/bench_main.cpp)
target_link_libraries(trendline_backtest_bench PRIVATE trendline_backtest)
target_compile_options(trendline_backtest_bench PRIVATE ${TL_WARNINGS})

if(NOT TARGET GTest::gtest_main)
  find_package(GTest REQUIRED)
endif()
foreach(t indicators bars data metrics strategies backtester)
  add_executable(backtest_${t}_test tests/${t}_test.cpp)
  target_link_libraries(backtest_${t}_test PRIVATE trendline_backtest GTest::gtest_main)
  target_compile_options(backtest_${t}_test PRIVATE ${TL_WARNINGS})
  add_test(NAME backtest_${t} COMMAND backtest_${t}_test)
endforeach()
