#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <vector>
#include "frontend_common/update/manifest.h"

namespace UpdateArchive {

struct ExtractResult {
    bool ok{};
    std::string error;
    std::vector<std::string> extracted_paths; // generic relative paths
};

using Progress = std::function<void(std::size_t done, std::size_t total)>;

// Safely extracts a ZIP into staging_dir. Rejects path traversal, absolute paths, ADS,
// symlinks/junction/reparse entries, unexpected files (not in manifest), and size/hash mismatches.
// staging_dir must exist and be empty or caller-managed; files are written only inside it.
[[nodiscard]] ExtractResult ExtractZipSecure(const std::filesystem::path& zip_path,
                                             const std::filesystem::path& staging_dir,
                                             const std::vector<UpdateManifest::ManifestFile>& expected_files,
                                             Progress progress = {});

} // namespace UpdateArchive
