cmake_minimum_required(VERSION 3.21)
project(zcash_wallet_ui_backend_test LANGUAGES CXX)

# The backend's own source, compiled against fakes/logos_sdk.h instead of the typed clients the
# builder generates: its slots, and its deliveries, run here end to end, answered by the test.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Core RemoteObjects Test)
find_package(nlohmann_json REQUIRED)

set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_executable(backend_test
    backend_test.cpp
    ${SRC}/zcash_wallet_ui_backend.cpp
    ${SRC}/qrcodegen.cpp
    ${SRC}/unlock_book.cpp)
qt6_add_repc_sources(backend_test ${SRC}/zcash_wallet_ui.rep)
# logos_module_context.h is the SDK's own (LOGOS_SDK_INCLUDE); logos_sdk.h and
# logos_qt_lp_bridge.h are the fakes.
target_include_directories(backend_test BEFORE PRIVATE fakes ${SRC} ${LOGOS_SDK_INCLUDE} ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(backend_test PRIVATE Qt6::Core Qt6::RemoteObjects Qt6::Test nlohmann_json::nlohmann_json)
