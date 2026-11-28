# SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.16)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(ui_visibility_tests LANGUAGES CXX)
    enable_testing()
endif()

set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Widgets Test)

add_executable(ui_visibility_tests
    ui_visibility.cpp
)

target_compile_features(ui_visibility_tests PRIVATE cxx_std_20)
target_compile_definitions(ui_visibility_tests PRIVATE QT_NO_CAST_FROM_ASCII QT_NO_CAST_TO_ASCII)
target_link_libraries(ui_visibility_tests PRIVATE zenchii_product Qt6::Widgets Qt6::Test)

add_test(NAME ui_visibility COMMAND ui_visibility_tests)
set_tests_properties(ui_visibility PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
