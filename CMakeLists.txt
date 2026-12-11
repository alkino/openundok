cmake_minimum_required(VERSION 3.20)
project(libopenundok LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(OPENUNDOK_BUILD_WEB "Build openweb (needs a compiler with -freflection)" ON)
option(OPENUNDOK_BUILD_TESTS "Build the tests (mock FSAPI device + Catch2)" ON)

find_package(pugixml REQUIRED)
find_package(CLI11 REQUIRED)

# cpp-httplib: upstream ships a CMake package, some distributions (Debian,
# Ubuntu) only ship a compiled library with a pkg-config file.
add_library(openundok_httplib INTERFACE)
find_package(httplib CONFIG QUIET)
if(httplib_FOUND)
  target_link_libraries(openundok_httplib INTERFACE httplib::httplib)
else()
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(CPP_HTTPLIB QUIET IMPORTED_TARGET cpp-httplib)
  endif()
  if(CPP_HTTPLIB_FOUND)
    target_link_libraries(openundok_httplib INTERFACE PkgConfig::CPP_HTTPLIB)
  else()
    # header-only httplib.h somewhere in the include path
    find_package(Threads REQUIRED)
    target_link_libraries(openundok_httplib INTERFACE Threads::Threads)
  endif()
endif()

add_library(openundok
        lib/src/client.cpp
        lib/src/http.cpp
        lib/src/parser.cpp
        lib/src/transport.cpp)

target_include_directories(openundok
        PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/lib/include>
        $<INSTALL_INTERFACE:include>
        PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/lib/include/openundok
)

target_link_libraries(openundok
        PRIVATE
        pugixml::pugixml
        openundok_httplib
)

add_executable(opencli cli/main.cpp)
target_link_libraries(opencli PRIVATE openundok CLI11::CLI11)

if(OPENUNDOK_BUILD_WEB)
  add_executable(openweb web/main.cpp)
  target_link_libraries(openweb PRIVATE openundok openundok_httplib CLI11::CLI11)
  target_compile_features(openweb PRIVATE cxx_std_26)
  target_compile_options(openweb PRIVATE -freflection)
endif()

if(OPENUNDOK_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
