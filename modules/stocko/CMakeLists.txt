# Stocko / InCred broker adapter. Everything except the Beast transports is
# pure and testable offline (no network, no credentials).
find_package(Boost REQUIRED COMPONENTS json)
find_package(OpenSSL REQUIRED)
find_package(Threads REQUIRED)
find_package(GTest REQUIRED)

add_library(trendline_stocko
  src/http_beast.cpp
  src/config.cpp
  src/oauth.cpp
  src/status.cpp
  src/api.cpp
  src/instruments.cpp
  src/feed.cpp
  src/ws_client.cpp
  src/broker.cpp)
target_include_directories(trendline_stocko PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(trendline_stocko PUBLIC trendline_engine Boost::json
                      PRIVATE OpenSSL::SSL OpenSSL::Crypto Threads::Threads)
target_compile_options(trendline_stocko PRIVATE ${TL_WARNINGS})

foreach(t http_test oauth_test status_limiter_test api_test instruments_test feed_test broker_test)
  add_executable(stocko_${t} tests/${t}.cpp)
  target_link_libraries(stocko_${t} PRIVATE trendline_stocko GTest::gtest_main)
  target_compile_options(stocko_${t} PRIVATE ${TL_WARNINGS})
  add_test(NAME stocko_${t} COMMAND stocko_${t})
endforeach()
