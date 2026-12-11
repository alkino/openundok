find_package(Catch2 3 QUIET)
if(NOT Catch2_FOUND)
  include(FetchContent)
  FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.7.1)
  FetchContent_MakeAvailable(Catch2)
  list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
endif()

find_package(Threads REQUIRED)

add_executable(openundok_tests
  mock_device.cpp
  test_client.cpp
  test_transport.cpp)

target_link_libraries(openundok_tests
  PRIVATE
  openundok
  openundok_httplib
  Threads::Threads
  Catch2::Catch2WithMain)

include(Catch)
catch_discover_tests(openundok_tests)
