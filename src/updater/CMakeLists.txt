# SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
# SPDX-License-Identifier: GPL-3.0-or-later

add_executable(zenchii-updater
    main.cpp
    updater.rc
    ../frontend_common/update_installer.cpp
    ../frontend_common/update/journal.cpp
    ../frontend_common/update/lock.cpp
    ../frontend_common/update/crypto.cpp
    ../frontend_common/update/manifest.cpp
    ../frontend_common/update/verify.cpp
    ../frontend_common/update/archive.cpp
    ../frontend_common/update/minizip/ioapi.c
    ../frontend_common/update/minizip/unzip.c
    ../frontend_common/update/minizip/iowin32.c
)
target_include_directories(zenchii-updater PRIVATE ${PROJECT_SOURCE_DIR}/src ${PROJECT_BINARY_DIR}/src)
target_compile_features(zenchii-updater PRIVATE cxx_std_20)
option(ZENCHII_TEST_UPDATE_TRUST "Legacy: enable test-only trust injection in zenchii-updater (NEVER for production)" OFF)
target_compile_definitions(zenchii-updater PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN NOCRYPT)
if (ZENCHII_TEST_UPDATE_TRUST)
    message(FATAL_ERROR "ZENCHII_TEST_UPDATE_TRUST must not be enabled for production zenchii-updater. Build zenchii-updater-test instead.")
endif()
if (ZENCHII_UPDATER_TEST_NO_UI)
    message(FATAL_ERROR "ZENCHII_UPDATER_TEST_NO_UI must not be enabled for production zenchii-updater. Build zenchii-updater-test instead.")
endif()

# Test-only updater for isolated E2E/security harnesses. Must never be packaged/released.
if (BUILD_TESTING OR LICHII_TESTS)
    add_executable(zenchii-updater-test
        main.cpp
        updater.rc
        ../frontend_common/update_installer.cpp
        ../frontend_common/update/journal.cpp
    ../frontend_common/update/lock.cpp
        ../frontend_common/update/crypto.cpp
        ../frontend_common/update/manifest.cpp
        ../frontend_common/update/verify.cpp
        ../frontend_common/update/archive.cpp
        ../frontend_common/update/minizip/ioapi.c
        ../frontend_common/update/minizip/unzip.c
        ../frontend_common/update/minizip/iowin32.c
    )
    target_include_directories(zenchii-updater-test PRIVATE ${PROJECT_SOURCE_DIR}/src ${PROJECT_BINARY_DIR}/src)
    target_compile_features(zenchii-updater-test PRIVATE cxx_std_20)
    target_compile_definitions(zenchii-updater-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN NOCRYPT ZENCHII_TEST_UPDATE_TRUST ZENCHII_UPDATER_TEST_NO_UI)
    target_link_libraries(zenchii-updater-test PRIVATE user32 shell32 ws2_32 crypt32 advapi32 OpenSSL::Crypto nlohmann_json::nlohmann_json fmt::fmt ZLIB::ZLIB)
    set_target_properties(zenchii-updater-test PROPERTIES WIN32_EXECUTABLE ON OUTPUT_NAME "zenchii-updater-test")
    if (MSVC)
        set_property(TARGET zenchii-updater-test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    else()
        target_link_options(zenchii-updater-test PRIVATE -static)
    endif()
endif()
target_link_libraries(zenchii-updater PRIVATE user32 shell32 ws2_32 crypt32 advapi32 OpenSSL::Crypto nlohmann_json::nlohmann_json fmt::fmt ZLIB::ZLIB)
set_target_properties(zenchii-updater PROPERTIES WIN32_EXECUTABLE ON OUTPUT_NAME "zenchii-updater")

# The helper runs from a temporary folder, away from the DLLs next to Zenchii.exe.
if (MSVC)
    set_property(TARGET zenchii-updater PROPERTY MSVC_RUNTIME_LIBRARY
                 "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    target_link_options(zenchii-updater PRIVATE -static)
endif()

# The PGO profile is trained on Zenchii.exe and does nothing for the updater.
if (CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    target_compile_options(zenchii-updater PRIVATE -fno-profile-instr-use)
endif()

# Legacy alias for existing scripts during migration.
if (NOT TARGET lichii-updater)
    add_custom_target(lichii-updater DEPENDS zenchii-updater)
endif()
