cmake_minimum_required(VERSION 3.25)
project(payd LANGUAGES CXX)

# payd in C++20, built one milestone at a time. PAYD_MILESTONE picks how much
# of the service (and its tests) to build: 1 money, 2 ledger, 3 payments,
# 4 HTTP API, 5 outbox and webhooks, 6 the service binary. A learner's
# workspace starts at 1 and raises it as each milestone's tests pass.
set(PAYD_MILESTONE 6 CACHE STRING "Highest milestone to build (1-6)")
set(PAYD_SANITIZE "" CACHE STRING "Build with a sanitizer: address, thread or undefined")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(cmake/warnings.cmake)
include(cmake/deps.cmake)

# ---- Milestone 1: money ------------------------------------------------------
add_library(payd_money src/error.cpp src/money.cpp)
target_include_directories(payd_money PUBLIC include)
payd_warnings(payd_money)

# ---- Milestone 2: ledger -----------------------------------------------------
if(PAYD_MILESTONE GREATER_EQUAL 2)
  add_library(payd_ledger src/ledger.cpp)
  target_link_libraries(payd_ledger PUBLIC payd_money)
  payd_warnings(payd_ledger)
endif()

# ---- Milestone 3: payments ---------------------------------------------------
if(PAYD_MILESTONE GREATER_EQUAL 3)
  add_library(payd_payment src/merchant.cpp src/payment.cpp)
  target_link_libraries(payd_payment PUBLIC payd_ledger)
  payd_warnings(payd_payment)
endif()

# ---- Milestone 4: HTTP API ---------------------------------------------------
if(PAYD_MILESTONE GREATER_EQUAL 4)
  add_library(payd_api src/sha256.cpp src/ratelimit.cpp src/idempotency.cpp src/api.cpp)
  target_link_libraries(payd_api PUBLIC payd_payment nlohmann_json::nlohmann_json)
  payd_warnings(payd_api)
endif()

# ---- Milestone 5: outbox and webhooks ----------------------------------------
if(PAYD_MILESTONE GREATER_EQUAL 5)
  add_library(payd_events src/outbox.cpp src/webhook.cpp)
  target_link_libraries(payd_events PUBLIC payd_api)
  payd_warnings(payd_events)
endif()

# ---- Milestone 6: the service -----------------------------------------------
if(PAYD_MILESTONE GREATER_EQUAL 6)
  add_library(payd_app src/http_server.cpp src/app.cpp)
  target_link_libraries(payd_app PUBLIC payd_events httplib::httplib)
  payd_warnings(payd_app)
  add_executable(payd app/main.cpp)
  target_link_libraries(payd PRIVATE payd_app)
  payd_warnings(payd)
endif()

# ---- Tests -------------------------------------------------------------------
enable_testing()
include(GoogleTest)
foreach(m RANGE 1 ${PAYD_MILESTONE})
  file(GLOB test_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/m${m}_*.cpp)
  if(NOT test_sources)
    continue()
  endif()
  add_executable(test_m${m} ${test_sources})
  target_include_directories(test_m${m} PRIVATE tests)
  set(lib payd_money payd_ledger payd_payment payd_api payd_events payd_app)
  math(EXPR idx "${m} - 1")
  list(GET lib ${idx} milestone_lib)
  target_link_libraries(test_m${m} PRIVATE ${milestone_lib} GTest::gtest_main)
  payd_warnings(test_m${m})
  gtest_discover_tests(test_m${m} DISCOVERY_TIMEOUT 60)
endforeach()
