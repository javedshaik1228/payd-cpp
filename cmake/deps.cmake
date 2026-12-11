# Third-party code, fetched at configure time and pinned to release tags.
# No package manager needed: CMake downloads each into the build directory.
include(FetchContent)

FetchContent_Declare(googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP ON
  SYSTEM) # their headers get no warnings from our strict flags
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE) # MSVC: same runtime as payd
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)

FetchContent_Declare(json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
  DOWNLOAD_EXTRACT_TIMESTAMP ON
  SYSTEM) # their headers get no warnings from our strict flags

FetchContent_Declare(httplib
  URL https://github.com/yhirose/cpp-httplib/archive/refs/tags/v0.18.1.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP ON
  SYSTEM) # their headers get no warnings from our strict flags
set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(googletest json)
if(PAYD_MILESTONE GREATER_EQUAL 6)
  FetchContent_MakeAvailable(httplib)
endif()

find_package(Threads REQUIRED)
