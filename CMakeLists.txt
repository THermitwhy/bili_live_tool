cmake_minimum_required(VERSION 3.20)

project(bili-live-cpp
    VERSION 0.1.0
    DESCRIPTION "Lightweight C++20 Bilibili live room client"
    LANGUAGES CXX
)

option(BILI_LIVE_CPP_BUILD_EXAMPLES "Build example programs" ON)
option(BILI_LIVE_CPP_USE_FETCHCONTENT "Fetch missing third-party dependencies" ON)

include(GNUInstallDirs)

include(FetchContent)

find_package(ZLIB QUIET)
if(NOT ZLIB_FOUND)
    if(NOT BILI_LIVE_CPP_USE_FETCHCONTENT)
        message(FATAL_ERROR "ZLIB not found. Enable BILI_LIVE_CPP_USE_FETCHCONTENT or install it.")
    endif()
    set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        zlib
        GIT_REPOSITORY https://github.com/madler/zlib.git
        GIT_TAG v1.3.1
    )
    FetchContent_MakeAvailable(zlib)
    if(TARGET zlibstatic AND NOT TARGET ZLIB::ZLIB)
        add_library(ZLIB::ZLIB ALIAS zlibstatic)
    elseif(TARGET zlib AND NOT TARGET ZLIB::ZLIB)
        add_library(ZLIB::ZLIB ALIAS zlib)
    endif()
endif()

find_package(nlohmann_json CONFIG QUIET)
if(NOT nlohmann_json_FOUND)
    if(NOT BILI_LIVE_CPP_USE_FETCHCONTENT)
        message(FATAL_ERROR "nlohmann_json not found. Enable BILI_LIVE_CPP_USE_FETCHCONTENT or install it.")
    endif()
    FetchContent_Declare(
        nlohmann_json
        GIT_REPOSITORY https://github.com/nlohmann/json.git
        GIT_TAG v3.11.3
    )
    FetchContent_MakeAvailable(nlohmann_json)
endif()

find_package(OpenSSL REQUIRED)

find_package(ixwebsocket CONFIG QUIET)
if(NOT ixwebsocket_FOUND)
    if(NOT BILI_LIVE_CPP_USE_FETCHCONTENT)
        message(FATAL_ERROR "ixwebsocket not found. Enable BILI_LIVE_CPP_USE_FETCHCONTENT or install it.")
    endif()
    set(USE_TLS ON CACHE BOOL "" FORCE)
    set(USE_OPEN_SSL ON CACHE BOOL "" FORCE)
    set(USE_MBED_TLS OFF CACHE BOOL "" FORCE)
    set(USE_ZLIB OFF CACHE BOOL "" FORCE)
    set(IXWEBSOCKET_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        ixwebsocket
        GIT_REPOSITORY https://github.com/machinezone/IXWebSocket.git
        GIT_TAG v11.4.6
    )
    FetchContent_MakeAvailable(ixwebsocket)
endif()

add_library(bili_live_cpp SHARED
    src/bili_live_c.cpp
    src/client.cpp
    src/handler.cpp
    src/http.cpp
    src/protocol.cpp
    src/wbi.cpp
)
add_library(bili_live_cpp::bili_live_cpp ALIAS bili_live_cpp)

target_compile_features(bili_live_cpp PUBLIC cxx_std_20)
target_compile_definitions(bili_live_cpp PRIVATE BILI_LIVE_CPP_BUILDING_DLL)
target_include_directories(bili_live_cpp
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(bili_live_cpp
    PUBLIC
        nlohmann_json::nlohmann_json
    PRIVATE
        ixwebsocket::ixwebsocket
        ZLIB::ZLIB
)

if(MSVC)
    target_compile_options(bili_live_cpp PRIVATE /W4 /permissive-)
else()
    target_compile_options(bili_live_cpp PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BILI_LIVE_CPP_BUILD_EXAMPLES)
    add_executable(bili-live-monitor examples/live_monitor.cpp)
    target_link_libraries(bili-live-monitor PRIVATE bili_live_cpp::bili_live_cpp)
endif()

install(TARGETS bili_live_cpp
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
install(FILES src/bili_live.hpp src/bili_live_c.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
