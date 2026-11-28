// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

namespace UpdateInstallState {

inline std::filesystem::path StateDir(const std::filesystem::path& install_dir) {
    return install_dir / ".zenchii-updater";
}
inline std::filesystem::path JournalPath(const std::filesystem::path& install_dir) {
    return StateDir(install_dir) / "journal.json";
}
inline std::filesystem::path HealthAckPath(const std::filesystem::path& install_dir) {
    return StateDir(install_dir) / "health-ack.json";
}
inline std::filesystem::path TrustStoreCachePath(const std::filesystem::path& install_dir) {
    return StateDir(install_dir) / "trust-store.json";
}
inline std::filesystem::path TrustStoreSigCachePath(const std::filesystem::path& install_dir) {
    return StateDir(install_dir) / "trust-store.json.sig";
}
inline std::filesystem::path BackupRoot(const std::filesystem::path& install_dir) {
    return StateDir(install_dir) / "backup";
}
inline std::filesystem::path StagingRoot(const std::filesystem::path& install_dir) {
    return StateDir(install_dir) / "staging";
}

} // namespace UpdateInstallState
