# SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Zenchii-owned design system. Kept as one small internal library so brand code
# has a clear owner and can be tested without pulling in emulator internals.
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_library(zenchii_product STATIC
    design/theme.cpp
    design/theme.h
    design/tokens.h
    design/zenchii.qrc
    product/action_page.cpp
    product/action_page.h
    product/directories_page.cpp
    product/directories_page.h
    product/library_page.cpp
    product/library_page.h
    product/product_page.cpp
    product/product_page.h
    product/product_shell.cpp
    product/product_shell.h
    util/dialog_geometry.cpp
    util/dialog_geometry.h
)

target_compile_features(zenchii_product PUBLIC cxx_std_20)
target_include_directories(zenchii_product PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(zenchii_product PUBLIC Qt6::Widgets)
