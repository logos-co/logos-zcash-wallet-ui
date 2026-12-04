cmake_minimum_required(VERSION 3.14)
project(ZcashWalletUiPlugin LANGUAGES CXX)

if(DEFINED ENV{LOGOS_MODULE_BUILDER_ROOT})
    include($ENV{LOGOS_MODULE_BUILDER_ROOT}/cmake/LogosModule.cmake)
else()
    message(FATAL_ERROR "LogosModule.cmake not found. Set LOGOS_MODULE_BUILDER_ROOT.")
endif()

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/metadata.json" METADATA_JSON)
string(JSON MODULE_NAME GET ${METADATA_JSON} name)

logos_module(
    NAME ${MODULE_NAME}
    REP_FILE src/zcash_wallet_ui.rep
    SOURCES
        src/zcash_wallet_ui_backend.h
        src/zcash_wallet_ui_backend.cpp
        src/unlock_book.h
        src/unlock_book.cpp
        src/qrcodegen.hpp
        src/qrcodegen.cpp
    INCLUDE_DIRS
        src
)
