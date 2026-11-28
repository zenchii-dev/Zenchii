// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace UpdateInstaller {

enum class TransactionState {
    Idle,
    Validating,
    Prepared,
    BackupCreated,
    Applying,
    FilesApplied,
    AwaitingHealthCheck,
    Committed,
    RollingBack,
    RolledBack,
    RecoveryRequired,
    Failed,
};

[[nodiscard]] std::string_view ToString(TransactionState state);
[[nodiscard]] std::filesystem::path JournalPath(const std::filesystem::path& install_dir);
[[nodiscard]] std::filesystem::path HealthAckPath(const std::filesystem::path& install_dir,
                                                  std::string_view transaction_id);

} // namespace UpdateInstaller
