cmake_minimum_required(VERSION 3.20)
project(trendline LANGUAGES CXX)
add_compile_definitions(TL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

if(POLICY CMP0167)
  cmake_policy(SET CMP0167 NEW)  # use Boost's own BoostConfig.cmake
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(TL_WARNINGS
  $<$<CXX_COMPILER_ID:MSVC>:/W4>
  $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic>)

add_library(trendline_risk engine/src/risk_gate.cpp)
target_include_directories(trendline_risk PUBLIC engine/include)
target_compile_options(trendline_risk PRIVATE ${TL_WARNINGS})

add_library(trendline_engine
  engine/src/paper_broker.cpp
  engine/src/pnl_tracker.cpp
  engine/src/event_log.cpp
  engine/src/order_pipeline.cpp)
target_link_libraries(trendline_engine PUBLIC trendline_risk)
target_compile_options(trendline_engine PRIVATE ${TL_WARNINGS})

find_package(Threads REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(Boost REQUIRED COMPONENTS json)

# JSON load/save for RiskConfig (Boost.JSON).
add_library(trendline_riskconfig engine/src/risk_config_json.cpp)
target_link_libraries(trendline_riskconfig PUBLIC trendline_risk PRIVATE Boost::json)
target_compile_options(trendline_riskconfig PRIVATE ${TL_WARNINGS})

# Durable SQLite event journal.
add_library(trendline_sqlite engine/src/sqlite_event_log.cpp)
target_link_libraries(trendline_sqlite PUBLIC trendline_engine PRIVATE SQLite3::SQLite3 Boost::json)
target_compile_options(trendline_sqlite PRIVATE ${TL_WARNINGS})

# Header-only: black_scholes.hpp, ist_time.hpp, engine_thread.hpp (needs Threads).
target_link_libraries(trendline_risk PUBLIC Threads::Threads)

add_executable(trendline_demo engine/src/demo_main.cpp)
target_link_libraries(trendline_demo PRIVATE trendline_engine)
target_compile_options(trendline_demo PRIVATE ${TL_WARNINGS})

enable_testing()
find_package(GTest REQUIRED)
foreach(t risk_gate_test types_test paper_broker_test pnl_tracker_test event_log_test
          order_pipeline_test end_to_end_test)
  add_executable(${t} tests/${t}.cpp)
  target_link_libraries(${t} PRIVATE trendline_engine GTest::gtest_main)
  target_compile_options(${t} PRIVATE ${TL_WARNINGS})
  add_test(NAME ${t} COMMAND ${t})
endforeach()
foreach(t risk_rules_test risk_config_test sqlite_event_log_test black_scholes_test
          engine_thread_test)
  add_executable(${t} tests/${t}.cpp)
  target_link_libraries(${t} PRIVATE trendline_engine trendline_riskconfig trendline_sqlite
                                     GTest::gtest_main)
  target_compile_options(${t} PRIVATE ${TL_WARNINGS})
  add_test(NAME ${t} COMMAND ${t})
endforeach()

# Optional modules. Each lives in its own directory with its own CMakeLists.txt
# (library target + its tests), so they can be developed independently.
option(TRENDLINE_MODULES "Build optional modules/*" ON)
foreach(m stocko backtest server)
  if(TRENDLINE_MODULES AND EXISTS ${CMAKE_SOURCE_DIR}/modules/${m}/CMakeLists.txt)
    add_subdirectory(modules/${m})
  endif()
endforeach()
