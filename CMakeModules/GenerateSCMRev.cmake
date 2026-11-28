# SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
# SPDX-License-Identifier: GPL-3.0-or-later

# SPDX-License-Identifier: GPL-2.0-or-later

# generate git/build information
include(GetSCMRev)

function(get_timestamp _var)
    string(TIMESTAMP timestamp UTC)
    set(${_var} "${timestamp}" PARENT_SCOPE)
endfunction()

get_timestamp(BUILD_DATE)

if (LICHII_BUILD_TAG MATCHES "^v?[0-9]+\\.[0-9]+\\.[0-9]+")
    set(BUILD_VERSION "${LICHII_BUILD_TAG}")
    set(IS_DEV_BUILD false)
elseif (DEFINED ZENCHII_VERSION AND NOT "${ZENCHII_VERSION}" STREQUAL "")
    set(BUILD_VERSION "${ZENCHII_VERSION}")
    set(IS_DEV_BUILD false)
elseif (LICHII_BUILD_TAG MATCHES "^build-[0-9]+$")
    set(BUILD_VERSION "${LICHII_BUILD_TAG}")
    set(IS_DEV_BUILD false)
else()
    string(SUBSTRING ${GIT_COMMIT} 0 10 BUILD_VERSION)
    set(BUILD_VERSION "${BUILD_VERSION}-${GIT_REFSPEC}")
    set(IS_DEV_BUILD true)
endif()

if (NOT LICHII_BUILD_PLATFORM)
    if (WIN32)
        set(LICHII_BUILD_PLATFORM "windows-x86_64")
    elseif (APPLE)
        set(LICHII_BUILD_PLATFORM "macos-arm64")
    elseif (UNIX)
        set(LICHII_BUILD_PLATFORM "linux-x86_64")
    endif()
endif()

if (NIGHTLY_BUILD)
    set(IS_NIGHTLY_BUILD true)
else()
    set(IS_NIGHTLY_BUILD false)
endif()

set(GIT_DESC ${BUILD_VERSION})

# Generate cpp with Git revision from template. Public builds use a stable
# identity: no branch, commit or compiler appears in user-facing build strings.
set(GIT_REFSPEC "public-release")
set(BUILD_AUTO_UPDATE_WEBSITE "https://github.com")
set(BUILD_AUTO_UPDATE_REPO "zenchii-dev/Zenchii")
set(BUILD_AUTO_UPDATE_STABLE_REPO "zenchii-dev/Zenchii")
set(BUILD_AUTO_UPDATE_STABLE_API "api.github.com")
set(BUILD_AUTO_UPDATE_API_PATH "/repos/zenchii-dev/Zenchii/releases?per_page=20")
if (NIGHTLY_BUILD)
    set(REPO_NAME "Zenchii Nightly")
else()
    set(REPO_NAME "Zenchii")
endif()

set(BUILD_ID "${BUILD_VERSION}")
set(BUILD_FULLNAME "${REPO_NAME} ${BUILD_VERSION} ")
set(CXX_COMPILER "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")

configure_file(scm_rev.cpp.in scm_rev.cpp @ONLY)
