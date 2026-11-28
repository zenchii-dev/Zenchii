// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "common/common_types.h"

namespace UpdateDownload {

// Verified download of a signed release asset. The file is written to a sibling temporary file and
// is only renamed into place after the exact signed size and SHA-256 have been verified.
struct Result {
    bool ok{};
    std::string error;
};

// Return false from progress to cancel. processed/total are bytes; total may be zero if unknown.
using ProgressCallback = std::function<bool(std::size_t processed, std::size_t total)>;

[[nodiscard]] Result DownloadVerified(const std::string& url, const std::string& path,
                                      const std::string& destination, u64 expected_size,
                                      std::string_view expected_sha256_hex,
                                      ProgressCallback progress = {});

} // namespace UpdateDownload
