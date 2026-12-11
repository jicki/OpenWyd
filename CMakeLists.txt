cmake_minimum_required(VERSION 3.20)

project(OpenWyd LANGUAGES C CXX)

option(OPENWYD_BUILD_SERVERS "Build the headless Linux game servers" ON)
option(OPENWYD_BUILD_TESTS "Build OpenWyd C++ gameplay unit tests" ON)

if(OPENWYD_BUILD_TESTS)
    enable_testing()
endif()

if(OPENWYD_BUILD_SERVERS)
    add_subdirectory(Servidor)
endif()
