// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"
#include "frontend_common/update/manifest.h"

namespace UpdateInstaller {

struct JournalFile {
    std::string relative_path;
    bool had_original{};
    bool replaced{};
    bool removed{};
    std::string original_sha256;
    std::string new_sha256;
    u64 original_size{};
    u64 new_size{};
};

struct TransactionJournal {
    int schema_version{1};
    std::string transaction_id;
    std::string state;
    std::string install_dir;
    std::string staging_dir;
    std::string backup_dir;
    std::string target_version;
    std::string previous_version;
    std::string channel;
    std::string asset_name;
    u64 asset_size{};
    std::string asset_sha256;
    std::string manifest_sha256;
    std::vector<JournalFile> files;
    // Manifest entries from the version that was installed before this transaction. Used to
    // restore an accurate manifest after a partial apply; absent in journals from older builds.
    std::vector<std::string> previous_manifest;
    std::string failure_reason;
    u64 created_at_unix{};
    u64 updated_at_unix{};
};

[[nodiscard]] std::optional<TransactionJournal> LoadJournal(const std::filesystem::path& path);
[[nodiscard]] bool SaveJournal(const std::filesystem::path& path, const TransactionJournal& journal);
[[nodiscard]] std::string MakeTransactionId();
[[nodiscard]] std::optional<std::string> Sha256FileHex(const std::filesystem::path& path);

} // namespace UpdateInstaller
