# Local HTTP/WebSocket server + web UI. Depends only on the IBroker interface.
find_package(Boost 1.80 REQUIRED COMPONENTS json)
find_package(Threads REQUIRED)

add_library(trendline_server
  src/api.cpp
  src/http_server.cpp
  src/demo_feed.cpp)
target_include_directories(trendline_server PUBLIC include)
target_link_libraries(trendline_server PUBLIC trendline_engine Boost::json Threads::Threads)
if(WIN32)
  target_link_libraries(trendline_server PUBLIC ws2_32 mswsock)
endif()
target_compile_options(trendline_server PRIVATE ${TL_WARNINGS})

add_executable(trendline_app src/app_main.cpp)
target_link_libraries(trendline_app PRIVATE trendline_server)
target_compile_definitions(trendline_app PRIVATE TL_UI_DIR="${CMAKE_CURRENT_SOURCE_DIR}/ui")
target_compile_options(trendline_app PRIVATE ${TL_WARNINGS})

# Ship the UI next to the executable (the app looks for ./ui first).
add_custom_command(TARGET trendline_app POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/ui $<TARGET_FILE_DIR:trendline_app>/ui)

foreach(t server_api_test server_smoke_test)
  add_executable(${t} tests/${t}.cpp)
  target_link_libraries(${t} PRIVATE trendline_server GTest::gtest_main)
  target_compile_definitions(${t} PRIVATE TL_UI_DIR="${CMAKE_CURRENT_SOURCE_DIR}/ui")
  target_compile_options(${t} PRIVATE ${TL_WARNINGS})
  add_test(NAME ${t} COMMAND ${t})
endforeach()
