# SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Explicitly enabled release utility. It is never part of the default GUI/test build.
add_executable(zenchii-update-sign update_sign.cpp)

target_compile_features(zenchii-update-sign PRIVATE cxx_std_20)
target_include_directories(zenchii-update-sign PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(zenchii-update-sign PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN NOCRYPT)
target_link_libraries(zenchii-update-sign PRIVATE frontend_common nlohmann_json::nlohmann_json
                                                   OpenSSL::Crypto ZLIB::ZLIB)
