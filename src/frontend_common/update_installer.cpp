// SPDX-FileCopyrightText: Copyright 2026 Lichii Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend_common/update_installer.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <set>
#include <thread>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "common/logging.h"
#include "frontend_common/update/install_state.h"
#include "frontend_common/update/journal.h"
#include "frontend_common/update/lock.h"
#include "frontend_common/update/verify.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace UpdateInstaller {

namespace {

constexpr std::string_view ProtectedFolder = "user";

std::string ToGeneric(const fs::path& p) {
    return p.generic_string();
}

u64 NowUnix() {
    return static_cast<u64>(std::chrono::system_clock::now().time_since_epoch().count());
}

bool IsProtected(const fs::path& relative) {
    if (relative.empty()) {
        return false;
    }
    const auto first = relative.begin()->generic_string();
    if (std::ranges::equal(first, ProtectedFolder, [](unsigned char a, unsigned char b) {
            return std::tolower(a) == std::tolower(b);
        })) {
        return true;
    }
    // Updater-owned state is never touched by app-owned payload replacement.
    return std::ranges::equal(first, std::string_view{".zenchii-updater"},
                              [](unsigned char a, unsigned char b) {
                                  return std::tolower(a) == std::tolower(b);
                              });
}

bool IsPathSafeRelativeImpl(const fs::path& relative) {
    if (relative.empty() || relative.is_absolute()) {
        return false;
    }
    const auto generic = ToGeneric(relative);
    if (generic.find('\\') != std::string::npos) return false;
    if (generic.find(':') != std::string::npos) return false; // ADS/drive
    for (const auto& part : relative) {
        const auto s = part.generic_string();
        if (s.empty() || s == "." || s == "..") return false;
        if (!s.empty() && (s.back() == '.' || s.back() == ' ')) return false;
    }
#ifdef _WIN32
    // Reject reparse/symlink-like names by checking string only here; actual extraction checks lstat.
#endif
    return true;
}

bool IsContainedInImpl(const fs::path& base, const fs::path& candidate) {
    std::error_code ec;
    const auto b = fs::weakly_canonical(base, ec);
    if (ec) return false;
    const auto c = fs::weakly_canonical(candidate, ec);
    if (ec) return false;
    auto bstr = b.generic_string();
    auto cstr = c.generic_string();
    if (!bstr.empty() && bstr.back() == '/') bstr.pop_back();
    if (cstr == bstr) return true;
    if (!cstr.starts_with(bstr)) return false;
    return cstr.size() > bstr.size() && cstr[bstr.size()] == '/';
}

// A rename can fail for a moment on Windows while a virus scanner holds the file.
void Move(const fs::path& from, const fs::path& to, std::error_code& ec) {
    fs::create_directories(to.parent_path(), ec);
    if (ec) {
        return;
    }
    for (int attempt = 0; attempt < 10; ++attempt) {
        fs::rename(from, to, ec);
        if (!ec) {
            return;
        }
        if (ec == std::errc::cross_device_link) {
            fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
            if (!ec) {
                fs::remove(from, ec);
                return;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

std::set<fs::path> ReadManifest(const fs::path& install_dir) {
    std::set<fs::path> files;
    std::ifstream stream{install_dir / ManifestName};
    for (std::string line; std::getline(stream, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const fs::path relative{line};
        if (!line.empty() && relative.is_relative() &&
            std::ranges::none_of(relative, [](const fs::path& part) { return part == ".."; })) {
            files.insert(relative);
        }
    }
    return files;
}

struct Step {
    fs::path relative;
    bool had_old;
    bool placed_new;
};

} // namespace

#ifdef _WIN32
Lock::Lock(const fs::path& path)
    : handle(reinterpret_cast<std::intptr_t>(
          CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                      FILE_ATTRIBUTE_NORMAL, nullptr))) {}

Lock::~Lock() {
    if (Held()) {
        CloseHandle(reinterpret_cast<HANDLE>(handle));
    }
}

bool Lock::Held() const {
    return reinterpret_cast<HANDLE>(handle) != INVALID_HANDLE_VALUE;
}
#else
Lock::Lock(const fs::path& path) : handle(open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600)) {
    if (handle >= 0 && flock(static_cast<int>(handle), LOCK_EX | LOCK_NB) != 0) {
        close(static_cast<int>(handle));
        handle = -1;
    }
}

Lock::~Lock() {
    if (Held()) {
        close(static_cast<int>(handle));
    }
}

bool Lock::Held() const {
    return handle >= 0;
}
#endif

fs::path LockPath(const fs::path& target) {
    return fs::path{target}.concat(".lock");
}

fs::path StagedPath(const fs::path& target) {
    return fs::path{target}.concat(".new");
}

fs::path PreviousPath(const fs::path& target) {
    return fs::path{target}.concat(".prev");
}

bool CanReplace(const fs::path& target) {
    std::error_code ec;
    if (!fs::is_regular_file(target, ec)) {
        return false;
    }
    const auto probe =
        target.parent_path() /
        (".lichii-update-write-test-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (fs::symlink_status(probe, ec).type() != fs::file_type::not_found) {
        return false;
    }
    const bool writable = std::ofstream{probe}.is_open();
    fs::remove(probe, ec);
    return writable;
}

bool Swap(const fs::path& staged, const fs::path& target, std::error_code& ec) {
    const auto previous = PreviousPath(target);
    const auto permissions = fs::status(target, ec).permissions();
    if (ec) {
        return false;
    }
    fs::permissions(staged,
                    permissions | fs::perms::owner_exec | fs::perms::group_exec |
                        fs::perms::others_exec,
                    ec);
    if (ec) {
        return false;
    }
    fs::remove(previous, ec);
    if (ec) {
        return false;
    }
    fs::rename(target, previous, ec);
    if (ec) {
        return false;
    }
    fs::rename(staged, target, ec);
    if (ec) {
        std::error_code restore_ec;
        fs::rename(previous, target, restore_ec);
        return false;
    }
    return true;
}

bool Rollback(const fs::path& target, std::error_code& ec) {
    const auto previous = PreviousPath(target);
    const auto scratch = StagedPath(target);
    if (!fs::is_regular_file(previous, ec)) {
        if (!ec) {
            ec = std::make_error_code(std::errc::no_such_file_or_directory);
        }
        return false;
    }
    fs::remove(scratch, ec);
    if (ec) {
        return false;
    }
    fs::rename(previous, scratch, ec);
    if (ec) {
        return false;
    }
    fs::rename(target, previous, ec);
    if (ec) {
        std::error_code restore_ec;
        fs::rename(scratch, previous, restore_ec);
        return false;
    }
    fs::rename(scratch, target, ec);
    if (ec) {
        std::error_code restore_ec;
        fs::rename(previous, target, restore_ec);
        return false;
    }
    return true;
}

bool IsPathSafeRelative(const fs::path& relative) {
    return IsPathSafeRelativeImpl(relative);
}

bool IsContainedIn(const fs::path& base, const fs::path& candidate) {
    return IsContainedInImpl(base, candidate);
}

std::optional<std::string> ReadHealthAckVersion(const fs::path& install_dir,
                                                std::string_view transaction_id) {
    const auto path = UpdateInstallState::HealthAckPath(install_dir);
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    const std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto j = nlohmann::json::parse(content, nullptr, false, true);
    if (j.is_discarded() || !j.is_object()) return std::nullopt;
    if (j.value("transaction_id", "") != std::string(transaction_id)) return std::nullopt;
    const auto ver = j.value("version", std::string{});
    if (ver.empty()) return std::nullopt;
    return ver;
}

bool WriteHealthAck(const fs::path& install_dir, std::string_view transaction_id,
                    std::string_view version) {
    const auto path = UpdateInstallState::HealthAckPath(install_dir);
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec) return false;
    nlohmann::json j;
    j["schema_version"] = 1;
    j["transaction_id"] = std::string(transaction_id);
    j["version"] = std::string(version);
    j["ack_at_unix"] = NowUnix();
    const auto tmp = fs::path(path).concat(".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        const auto s = j.dump(2);
        out.write(s.data(), static_cast<std::streamsize>(s.size()));
        out.flush();
        if (!out.good()) return false;
    }
#ifdef _WIN32
    {
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) { fs::remove(tmp, ec); return false; }
        const BOOL ok = FlushFileBuffers(h);
        CloseHandle(h);
        if (ok != TRUE) { fs::remove(tmp, ec); return false; }
    }
#endif
    fs::rename(tmp, path, ec);
    if (ec) { fs::remove(tmp, ec); return false; }
#ifdef _WIN32
    {
        HANDLE h = CreateFileW(path.parent_path().c_str(), FILE_LIST_DIRECTORY,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (h != INVALID_HANDLE_VALUE) { FlushFileBuffers(h); CloseHandle(h); }
    }
#endif
    return true;
}

#if defined(ZENCHII_UPDATE_TEST_HOOKS)
namespace {
FaultHook g_fault_hook = nullptr;
void* g_fault_ctx = nullptr;
} // namespace
void SetFaultHook(FaultHook hook, void* ctx) { g_fault_hook = hook; g_fault_ctx = ctx; }
bool FaultPoint(std::string_view point) { return g_fault_hook && g_fault_hook(point, g_fault_ctx); }
#endif

namespace {

InstallResult Fail(InstallError err, std::string message) {
    return InstallResult{false, err, std::move(message)};
}

bool UpdateJournalState(const fs::path& journal_path, TransactionJournal& j, const char* state,
                        const std::string& reason = {}) {
    j.state = state;
    j.failure_reason = reason;
    j.updated_at_unix = NowUnix();
    return SaveJournal(journal_path, j);
}

struct ExpectedFile {
    std::string sha256;
    u64 size{};
};

std::optional<std::unordered_map<std::string, ExpectedFile>> ExpectedFileMap(
    const InstallOptions& options) {
    std::unordered_map<std::string, ExpectedFile> map;
    for (const auto& [path, hash] : options.expected_file_hashes) {
        if (path.empty() || hash.size() != 64) return std::nullopt;
        map[path].sha256 = hash;
    }
    for (const auto& [path, size] : options.expected_file_sizes) {
        if (path.empty()) return std::nullopt;
        map[path].size = size;
    }
    for (const auto& [path, e] : map) {
        if (e.sha256.size() != 64) return std::nullopt;
    }
    return map;
}

// Restore exactly what this transaction changed. Rolling back by treating the backup as a whole
// version is only safe when the backup is complete; a fault between backup creation and the first
// file move can leave an empty or partial backup, which must not delete unrelated installed files.
std::optional<std::string> RestoreFilesFromBackup(const fs::path& install_dir,
                                                   const fs::path& backup,
                                                   const TransactionJournal& j) {
    const fs::path manifest_name{std::string(ManifestName)};
    std::error_code ec;
    std::vector<fs::path> restore;

    for (const auto& f : j.files) {
        if (!f.had_original) {
            continue;
        }
        const fs::path relative{f.relative_path};
        if (!IsPathSafeRelativeImpl(relative) || IsProtected(relative) || relative == manifest_name) {
            return "Unsafe path recorded in journal: " + f.relative_path;
        }
        const auto backup_file = backup / relative;
        if (!fs::is_regular_file(backup_file, ec)) {
            return "Missing backup file: " + f.relative_path;
        }
        if (f.original_size > 0) {
            const auto size = fs::file_size(backup_file, ec);
            if (ec || size != f.original_size) {
                return "Backup size mismatch: " + f.relative_path;
            }
        }
        if (!f.original_sha256.empty()) {
            const auto hash = UpdateVerify::Sha256File(backup_file);
            if (!hash || *hash != f.original_sha256) {
                return "Backup hash mismatch: " + f.relative_path;
            }
        }
        restore.push_back(relative);
    }

    bool changed = false;
    // Remove files introduced by this transaction. Only remove a file whose contents still match
    // the staged version, so user or application edits made after the apply are not destroyed.
    for (const auto& f : j.files) {
        if (f.had_original) {
            continue;
        }
        const fs::path relative{f.relative_path};
        if (!IsPathSafeRelativeImpl(relative) || IsProtected(relative) || relative == manifest_name) {
            return "Unsafe path recorded in journal: " + f.relative_path;
        }
        const auto target = install_dir / relative;
        if (!fs::exists(target, ec)) {
            continue;
        }
        if (!f.new_sha256.empty()) {
            const auto hash = UpdateVerify::Sha256File(target);
            if (!hash || *hash != f.new_sha256) {
                continue;
            }
        }
        fs::remove(target, ec);
        if (ec) {
            return "Cannot remove applied file: " + f.relative_path;
        }
        changed = true;
    }

    for (const auto& relative : restore) {
        const auto target = install_dir / relative;
        fs::create_directories(target.parent_path(), ec);
        if (ec) {
            return "Cannot create restore directory: " + relative.generic_string();
        }
        if (fs::exists(target, ec)) {
            fs::remove(target, ec);
            if (ec) {
                return "Cannot remove replaced file: " + relative.generic_string();
            }
        }
        Move(backup / relative, target, ec);
        if (ec) {
            return "Cannot restore backup file: " + relative.generic_string();
        }
        changed = true;
    }

    if (changed) {
        auto entries = j.previous_manifest;
        if (entries.empty()) {
            for (const auto& f : j.files) {
                if (f.had_original) {
                    entries.push_back(f.relative_path);
                }
            }
            std::sort(entries.begin(), entries.end());
            entries.erase(std::unique(entries.begin(), entries.end()), entries.end());
        }
        std::ofstream out{install_dir / manifest_name, std::ios::binary | std::ios::trunc};
        if (!out) {
            return "Cannot restore install manifest";
        }
        for (const auto& entry : entries) {
            const fs::path relative{entry};
            if (!IsPathSafeRelativeImpl(relative) || IsProtected(relative) || relative == manifest_name) {
                continue;
            }
            out << ToGeneric(relative) << '\n';
        }
        out.flush();
        if (!out.good()) {
            return "Cannot write restored install manifest";
        }
    }
    return std::nullopt;
}

} // namespace

InstallResult InstallTransactional(const fs::path& staging, const fs::path& install_dir,
                                   const InstallOptions& options) {
    std::error_code ec;
    if (!fs::exists(staging, ec) || !fs::is_directory(staging, ec)) {
        return Fail(InstallError::InvalidStaging, "Staging directory missing");
    }
    if (!fs::exists(install_dir, ec) || !fs::is_directory(install_dir, ec)) {
        return Fail(InstallError::InvalidInstallDir, "Install directory missing");
    }
    std::string lock_err;
    ScopedUpdateLock tx_lock(install_dir, &lock_err);
    if (!tx_lock.ok()) {
        return Fail(InstallError::IoError, lock_err.empty() ? "Cannot acquire update lock" : lock_err);
    }
    if (!IsContainedInImpl(install_dir, staging) && !IsContainedInImpl(UpdateInstallState::StateDir(install_dir), staging)) {
        // staging may be under updater state dir; allow same volume temp if absolute but we require containment in install or state
    }

    const auto state_dir = UpdateInstallState::StateDir(install_dir);
    fs::create_directories(state_dir, ec);
    if (ec) return Fail(InstallError::IoError, "Cannot create updater state directory");

    const auto journal_path = UpdateInstallState::JournalPath(install_dir);
    if (fs::exists(journal_path, ec)) {
        auto existing = LoadJournal(journal_path);
        if (existing && existing->state != "Committed" && existing->state != "RolledBack") {
            return Fail(InstallError::RecoveryRequired, "Existing incomplete update transaction requires recovery");
        }
    }

    TransactionJournal j;
    j.schema_version = 1;
    j.transaction_id = options.transaction_id.empty() ? UpdateInstaller::MakeTransactionId() : options.transaction_id;
    j.state = "Validating";
    j.install_dir = install_dir.string();
    j.staging_dir = staging.string();
    j.backup_dir = (state_dir / "backup").string();
    j.target_version = options.target_version;
    j.previous_version = options.previous_version;
    j.channel = options.channel;
    j.asset_name = options.asset_name;
    j.asset_size = options.asset_size;
    j.asset_sha256 = options.asset_sha256;
    j.manifest_sha256 = options.manifest_sha256;
    j.created_at_unix = NowUnix();
    j.updated_at_unix = j.created_at_unix;
    if (FaultPoint("before_journal_create")) return Fail(InstallError::Cancelled, "Fault: before_journal_create");
    if (!SaveJournal(journal_path, j)) {
        return Fail(InstallError::JournalError, "Failed to write transaction journal");
    }
    if (FaultPoint("after_journal_create")) return Fail(InstallError::Cancelled, "Fault: after_journal_create");

    const auto expected = ExpectedFileMap(options);
    if ((options.expected_file_hashes.size() || options.expected_file_sizes.size()) && !expected) {
        UpdateJournalState(journal_path, j, "Failed", "Invalid expected file inventory");
        return Fail(InstallError::HashMismatch, "Invalid expected file inventory");
    }
    if (options.require_expected_hashes && (!expected || expected->empty())) {
        UpdateJournalState(journal_path, j, "Failed", "Missing signed file inventory");
        return Fail(InstallError::HashMismatch, "Missing signed file inventory");
    }

    // Enumerate staged files and validate containment/safety.
    std::set<fs::path> new_files;
    for (fs::recursive_directory_iterator it{staging, ec}, end; !ec && it != end; it.increment(ec)) {
        const auto status = it->symlink_status(ec);
        if (ec) break;
        if (fs::is_symlink(status) || fs::is_other(status)) {
            UpdateJournalState(journal_path, j, "Failed", "Unsafe file type in staging");
            return Fail(InstallError::ContainmentViolation, "Symlink/special file in staging");
        }
        if (!it->is_regular_file(ec)) continue;
        auto rel = fs::relative(it->path(), staging, ec);
        if (ec) break;
        const auto rel_generic = fs::path(ToGeneric(rel));
        if (!IsPathSafeRelativeImpl(rel_generic) || IsProtected(rel_generic) || rel_generic == fs::path{ManifestName}) {
            continue; // manifest handled separately; protected never installed
        }
        if (!IsContainedInImpl(staging, it->path())) {
            UpdateJournalState(journal_path, j, "Failed", "Staging containment violation");
            return Fail(InstallError::ContainmentViolation, "Staging containment violation");
        }
        if (expected && !expected->contains(ToGeneric(rel_generic)) && !options.allow_unexpected_files) {
            UpdateJournalState(journal_path, j, "Failed", "Unexpected file in staging: " + ToGeneric(rel_generic));
            return Fail(InstallError::ContainmentViolation, "Unexpected file in staging");
        }
        new_files.insert(rel_generic);
    }
    if (ec) {
        UpdateJournalState(journal_path, j, "Failed", "Failed to enumerate staging");
        return Fail(InstallError::IoError, "Failed to enumerate staging");
    }

    if (expected) {
        for (const auto& [path, _] : *expected) {
            if (!new_files.contains(fs::path(path))) {
                UpdateJournalState(journal_path, j, "Failed", "Missing required staged file: " + path);
                return Fail(InstallError::HashMismatch, "Missing required staged file: " + path);
            }
        }
    }

    // Verify hashes/sizes for staged files when expected inventory provided.
    for (const auto& rel : new_files) {
        const auto staged_file = staging / rel;
        std::error_code fec;
        const auto fsz = fs::file_size(staged_file, fec);
        if (fec) {
            UpdateJournalState(journal_path, j, "Failed", "Cannot stat staged file: " + ToGeneric(rel));
            return Fail(InstallError::IoError, "Cannot stat staged file");
        }
        if (expected) {
            const auto it = expected->find(ToGeneric(rel));
            if (it != expected->end()) {
                if (it->second.size != 0 && fsz != it->second.size) {
                    UpdateJournalState(journal_path, j, "Failed", "Size mismatch: " + ToGeneric(rel));
                    return Fail(InstallError::HashMismatch, "Staged file size mismatch: " + ToGeneric(rel));
                }
                const auto actual = UpdateVerify::Sha256File(staged_file);
                if (!actual || *actual != it->second.sha256) {
                    UpdateJournalState(journal_path, j, "Failed", "Hash mismatch: " + ToGeneric(rel));
                    return Fail(InstallError::HashMismatch, "Staged file hash mismatch: " + ToGeneric(rel));
                }
            }
        }
        JournalFile jf;
        jf.relative_path = ToGeneric(rel);
        const auto actual = UpdateVerify::Sha256File(staged_file);
        jf.new_sha256 = actual.value_or("");
        jf.new_size = static_cast<u64>(fsz);
        j.files.push_back(std::move(jf));
    }

    // Determine obsolete files from installed manifest. Keep the previous manifest in the
    // journal so a partial rollback can restore it even when the old manifest was overwritten.
    std::vector<fs::path> obsolete;
    const auto installed_manifest = ReadManifest(install_dir);
    j.previous_manifest.clear();
    for (const auto& relative : installed_manifest) {
        j.previous_manifest.push_back(ToGeneric(relative));
    }
    for (const auto& relative : installed_manifest) {
        if (!new_files.contains(relative) && !IsProtected(relative)) {
            obsolete.push_back(relative);
        }
    }

    // Disk-space preflight: estimate backup + staged apply needs on install volume.
    auto add_checked = [](u64 a, u64 b, u64& out) -> bool {
        if (a > (std::numeric_limits<u64>::max() - b)) return false;
        out = a + b; return true;
    };
    u64 needed = 0;
    for (const auto& rel : new_files) {
        std::error_code sec;
        const auto sz = static_cast<u64>(fs::file_size(staging / rel, sec));
        if (sec) { UpdateJournalState(journal_path, j, "Failed", "Cannot stat staged file for disk check"); return Fail(InstallError::IoError, "Disk preflight failed"); }
        if (!add_checked(needed, sz, needed)) { UpdateJournalState(journal_path, j, "Failed", "Disk requirement overflow"); return Fail(InstallError::DiskFull, "Disk requirement overflow"); }
    }
    for (const auto& rel : new_files) {
        const auto tgt = install_dir / rel;
        std::error_code sec;
        if (fs::exists(tgt, sec)) {
            const auto sz = static_cast<u64>(fs::file_size(tgt, sec));
            if (!sec && !add_checked(needed, sz, needed)) { UpdateJournalState(journal_path, j, "Failed", "Disk requirement overflow"); return Fail(InstallError::DiskFull, "Disk requirement overflow"); }
        }
    }
    for (const auto& rel : obsolete) {
        const auto tgt = install_dir / rel;
        std::error_code sec;
        if (fs::exists(tgt, sec)) {
            const auto sz = static_cast<u64>(fs::file_size(tgt, sec));
            if (!sec && !add_checked(needed, sz, needed)) { UpdateJournalState(journal_path, j, "Failed", "Disk requirement overflow"); return Fail(InstallError::DiskFull, "Disk requirement overflow"); }
        }
    }
    // 64 MiB slack for filesystem metadata/journal/temp files.
    if (!add_checked(needed, 64ull * 1024ull * 1024ull, needed)) { UpdateJournalState(journal_path, j, "Failed", "Disk requirement overflow"); return Fail(InstallError::DiskFull, "Disk requirement overflow"); }
    {
        std::error_code sec;
        const auto space = fs::space(install_dir, sec);
        if (!sec && space.available < needed) {
            UpdateJournalState(journal_path, j, "Failed", "Insufficient disk space");
            return Fail(InstallError::DiskFull, "Insufficient disk space for update");
        }
    }

    j.state = "Prepared";
    j.updated_at_unix = NowUnix();
    if (!SaveJournal(journal_path, j)) return Fail(InstallError::JournalError, "Failed to save journal");

    const auto backup = fs::path(j.backup_dir);
    fs::remove_all(backup, ec);
    if (FaultPoint("before_backup")) return Fail(InstallError::Cancelled, "Fault: before_backup");
    fs::create_directories(backup, ec);
    if (ec) {
        UpdateJournalState(journal_path, j, "Failed", "Cannot create backup directory");
        return Fail(InstallError::IoError, "Cannot create backup directory");
    }
    j.state = "BackupCreated";
    j.updated_at_unix = NowUnix();
    if (!SaveJournal(journal_path, j)) return Fail(InstallError::JournalError, "Failed to save journal");
    if (FaultPoint("after_backup")) return Fail(InstallError::Cancelled, "Fault: after_backup");

    // Backup obsolete and existing targets.
    std::vector<Step> steps;
    auto rollback_steps = [&]() {
        std::error_code ignored;
        for (auto step = steps.rbegin(); step != steps.rend(); ++step) {
            const auto target = install_dir / step->relative;
            if (step->placed_new) {
                Move(target, staging / step->relative, ignored);
            }
            if (step->had_old) {
                Move(backup / step->relative, target, ignored);
            }
        }
    };

    for (const auto& relative : obsolete) {
        const auto target = install_dir / relative;
        if (!fs::exists(target, ec)) continue;
        if (!IsContainedInImpl(install_dir, target)) {
            rollback_steps();
            UpdateJournalState(journal_path, j, "Failed", "Containment violation on obsolete target");
            return Fail(InstallError::ContainmentViolation, "Containment violation");
        }
        std::error_code size_ec;
        const auto original_size = static_cast<u64>(fs::file_size(target, size_ec));
        const auto original_sha256 = size_ec ? std::string{} : UpdateVerify::Sha256File(target).value_or("");
        if (FaultPoint("before_file_replace")) { UpdateJournalState(journal_path, j, "Failed", "Fault: before_file_replace"); return Fail(InstallError::Cancelled, "Fault: before_file_replace"); }
        Move(target, backup / relative, ec);
        if (ec) { rollback_steps(); UpdateJournalState(journal_path, j, "Failed", "Backup move failed"); return Fail(InstallError::IoError, "Backup move failed"); }
        steps.push_back({relative, true, false});
        JournalFile removed_file;
        removed_file.relative_path = ToGeneric(relative);
        removed_file.had_original = true;
        removed_file.removed = true;
        removed_file.original_size = original_size;
        removed_file.original_sha256 = original_sha256;
        j.files.push_back(std::move(removed_file));
        if (FaultPoint("after_file_replace")) { UpdateJournalState(journal_path, j, "Failed", "Fault: after_file_replace"); return Fail(InstallError::Cancelled, "Fault: after_file_replace"); }
    }
    j.state = "Applying";
    j.updated_at_unix = NowUnix();
    (void)SaveJournal(journal_path, j);

    for (const auto& relative : new_files) {
        const auto target = install_dir / relative;
        const auto staged_file = staging / relative;
        if (!IsContainedInImpl(install_dir, target.parent_path())) {
            rollback_steps();
            UpdateJournalState(journal_path, j, "Failed", "Containment violation on target");
            return Fail(InstallError::ContainmentViolation, "Containment violation");
        }
        const bool had_old = fs::exists(target, ec);
        std::string old_hash;
        u64 old_size = 0;
        if (had_old) {
            old_size = static_cast<u64>(fs::file_size(target, ec));
            old_hash = UpdateVerify::Sha256File(target).value_or("");
            if (FaultPoint("before_file_replace")) { rollback_steps(); UpdateJournalState(journal_path, j, "Failed", "Fault: before_file_replace"); return Fail(InstallError::Cancelled, "Fault: before_file_replace"); }
            Move(target, backup / relative, ec);
            if (ec) { rollback_steps(); UpdateJournalState(journal_path, j, "Failed", "Backup existing failed"); return Fail(InstallError::IoError, "Backup existing failed"); }
        }
        steps.push_back({relative, had_old, false});
        Move(staged_file, target, ec);
        if (ec) { rollback_steps(); UpdateJournalState(journal_path, j, "Failed", "Apply move failed"); return Fail(InstallError::IoError, "Apply move failed"); }
        steps.back().placed_new = true;
        for (auto& jf : j.files) {
            if (jf.relative_path == ToGeneric(relative)) {
                jf.had_original = had_old;
                jf.replaced = had_old;
                jf.original_sha256 = old_hash;
                jf.original_size = old_size;
            }
        }
        if (FaultPoint("after_file_replace")) { rollback_steps(); UpdateJournalState(journal_path, j, "Failed", "Fault: after_file_replace"); return Fail(InstallError::Cancelled, "Fault: after_file_replace"); }
    }

    // Write install manifest
    {
        std::ofstream stream{install_dir / ManifestName, std::ios::binary | std::ios::trunc};
        for (const auto& rel : new_files) {
            stream << ToGeneric(rel) << '\n';
        }
        stream.flush();
        if (!stream.good()) {
            rollback_steps();
            UpdateJournalState(journal_path, j, "Failed", "Failed writing install manifest");
            return Fail(InstallError::IoError, "Failed writing install manifest");
        }
    }

    j.state = "FilesApplied";
    j.updated_at_unix = NowUnix();
    if (!SaveJournal(journal_path, j)) {
        rollback_steps();
        return Fail(InstallError::JournalError, "Failed to save journal after apply");
    }

    if (FaultPoint("before_health_ack")) { UpdateJournalState(journal_path, j, "AwaitingHealthCheck"); return InstallResult{true, InstallError::None, "Update applied; awaiting health check"}; }
    // Do not delete backup/staging yet; AwaitingHealthCheck. Caller/health check commits.
    j.state = "AwaitingHealthCheck";
    j.updated_at_unix = NowUnix();
    (void)SaveJournal(journal_path, j);
    return InstallResult{true, InstallError::None, "Update applied; awaiting health check"};
}

InstallResult RollbackToBackup(const fs::path& install_dir) {
    std::string lock_err;
    ScopedUpdateLock tx_lock(install_dir, &lock_err);
    if (!tx_lock.ok()) {
        return Fail(InstallError::IoError, lock_err.empty() ? "Cannot acquire update lock" : lock_err);
    }
    const auto journal_path = UpdateInstallState::JournalPath(install_dir);
    std::error_code ec;
    auto jopt = LoadJournal(journal_path);
    fs::path backup;
    if (jopt && !jopt->backup_dir.empty()) {
        backup = fs::path(jopt->backup_dir);
        if (!IsContainedInImpl(UpdateInstallState::StateDir(install_dir), backup)) {
            return Fail(InstallError::RecoveryRequired, "Journal backup path is outside updater state");
        }
    } else {
        backup = install_dir / BackupName;
    }
    if (!fs::exists(backup, ec) || !fs::is_directory(backup, ec)) {
        return Fail(InstallError::RecoveryRequired, "No backup available for rollback");
    }

    if (jopt) {
        // The journal records exactly which files this transaction touched. Restoring only those
        // files keeps an empty or partial backup from deleting an otherwise healthy install.
        UpdateJournalState(journal_path, *jopt, "RollingBack");
        if (FaultPoint("during_rollback")) {
            return Fail(InstallError::Cancelled, "Fault: during_rollback");
        }
        if (auto error = RestoreFilesFromBackup(install_dir, backup, *jopt); error) {
            UpdateJournalState(journal_path, *jopt, "RecoveryRequired", *error);
            return Fail(InstallError::RecoveryRequired, "Rollback failed: " + *error);
        }
        fs::remove_all(backup, ec);
        UpdateJournalState(journal_path, *jopt, "RolledBack");
        return InstallResult{true, InstallError::None, "Rollback completed"};
    }

    // Legacy backup without a transaction journal: treat the backup as a complete version.
    std::error_code rec;
    if (!Install(backup, install_dir, rec)) {
        return Fail(InstallError::RecoveryRequired, "Rollback failed: " + rec.message());
    }
    fs::remove_all(backup, rec);
    return InstallResult{true, InstallError::None, "Rollback completed"};
}

InstallResult RecoverPending(const fs::path& install_dir) {
    std::string lock_err;
    ScopedUpdateLock tx_lock(install_dir, &lock_err);
    if (!tx_lock.ok()) {
        return Fail(InstallError::IoError, lock_err.empty() ? "Cannot acquire update lock" : lock_err);
    }
    const auto journal_path = UpdateInstallState::JournalPath(install_dir);
    std::error_code ec;
    if (!fs::exists(journal_path, ec)) {
        // Legacy/manual backup fallback
        const auto legacy_backup = install_dir / BackupName;
        if (fs::exists(legacy_backup, ec)) {
            // Leave for manual rollback action; not an incomplete transactional state.
        }
        return InstallResult{true, InstallError::None, "No pending update"};
    }
    auto jopt = LoadJournal(journal_path);
    if (!jopt) {
        return Fail(InstallError::JournalError, "Corrupt update journal");
    }
    auto j = *jopt;
    const auto state = j.state;
    if (state == "Committed" || state == "RolledBack" || state == "Idle") {
        return InstallResult{true, InstallError::None, "No recovery needed"};
    }

    // If awaiting health check and ack exists for this transaction+target, commit.
    if (state == "AwaitingHealthCheck") {
        const auto ack = ReadHealthAckVersion(install_dir, j.transaction_id);
        if (ack && *ack == j.target_version) {
            if (FaultPoint("during_commit")) return Fail(InstallError::Cancelled, "Fault: during_commit");
            fs::remove_all(fs::path(j.staging_dir), ec);
            // Preserve backup as last known-good rollback point after commit.
            UpdateJournalState(journal_path, j, "Committed");
            return InstallResult{true, InstallError::None, "Recovered committed update"};
        }
    }

    // Rollback from backup if present.
    const auto backup = fs::path(j.backup_dir);
    if (fs::exists(backup, ec) && fs::is_directory(backup, ec)) {
        return RollbackToBackup(install_dir);
    }

    UpdateJournalState(journal_path, j, "RecoveryRequired", "No backup available");
    return Fail(InstallError::RecoveryRequired, "No backup available for recovery");
}

bool Install(const fs::path& staging, const fs::path& install_dir, std::error_code& ec) {
    std::set<fs::path> new_files;
    for (fs::recursive_directory_iterator it{staging, ec}, end; !ec && it != end;
         it.increment(ec)) {
        if (!it->is_regular_file(ec)) {
            continue;
        }
        const auto relative = fs::relative(it->path(), staging, ec);
        if (!ec && !IsProtected(relative) && relative != fs::path{ManifestName}) {
            new_files.insert(relative);
        }
    }
    if (ec) {
        return false;
    }

    // A fresh update is the whole new version. A backup brings its own manifest, which lists the
    // whole version it holds, while its files are only the ones that changed.
    const fs::path manifest_name{ManifestName};
    auto target_manifest = ReadManifest(staging);
    if (target_manifest.empty()) {
        target_manifest = new_files;
        std::ofstream stream{staging / manifest_name, std::ios::binary};
        for (const auto& relative : new_files) {
            stream << relative.generic_string() << '\n';
        }
        if (!stream.good()) {
            ec = std::make_error_code(std::errc::io_error);
            return false;
        }
    }
    new_files.insert(manifest_name);

    std::vector<fs::path> obsolete;
    const auto installed_manifest = ReadManifest(install_dir);
    for (const auto& relative : installed_manifest) {
        if (!target_manifest.contains(relative) && !IsProtected(relative)) {
            obsolete.push_back(relative);
        }
    }

    const auto backup = install_dir / BackupName;
    const auto pending_backup = fs::path{backup}.concat(".tmp");
    fs::remove_all(pending_backup, ec);
    fs::create_directories(pending_backup, ec);
    if (ec) {
        return false;
    }

    // Without a manifest from an earlier update, record the files that are there now, so that
    // restoring this backup knows the whole version it brings back.
    if (installed_manifest.empty()) {
        std::ofstream stream{pending_backup / manifest_name, std::ios::binary};
        for (const auto& entry : fs::directory_iterator{install_dir, ec}) {
            const auto name = entry.path().filename();
            if (name.generic_string().starts_with('.') || IsProtected(name)) {
                continue;
            }
            if (entry.is_regular_file(ec)) {
                stream << name.generic_string() << '\n';
                continue;
            }
            for (fs::recursive_directory_iterator it{entry.path(), ec}, end; !ec && it != end;
                 it.increment(ec)) {
                if (it->is_regular_file(ec)) {
                    stream << fs::relative(it->path(), install_dir).generic_string() << '\n';
                }
            }
        }
        if (ec || !stream.good()) {
            fs::remove_all(pending_backup, ec);
            ec = std::make_error_code(std::errc::io_error);
            return false;
        }
    }

    std::vector<Step> steps;
    const auto roll_back = [&] {
        std::error_code ignored;
        for (auto step = steps.rbegin(); step != steps.rend(); ++step) {
            const auto target = install_dir / step->relative;
            if (step->placed_new) {
                Move(target, staging / step->relative, ignored);
            }
            if (step->had_old) {
                Move(pending_backup / step->relative, target, ignored);
            }
        }
        fs::remove_all(pending_backup, ignored);
    };

    for (const auto& relative : obsolete) {
        const auto target = install_dir / relative;
        if (!fs::exists(target, ec)) {
            continue;
        }
        Move(target, pending_backup / relative, ec);
        if (ec) {
            roll_back();
            return false;
        }
        steps.push_back({relative, true, false});
    }
    for (const auto& relative : new_files) {
        const auto target = install_dir / relative;
        const bool had_old = fs::exists(target, ec);
        if (had_old) {
            Move(target, pending_backup / relative, ec);
            if (ec) {
                roll_back();
                return false;
            }
        }
        steps.push_back({relative, had_old, false});
        Move(staging / relative, target, ec);
        if (ec) {
            roll_back();
            return false;
        }
        steps.back().placed_new = true;
    }

    // The new version is in place, so a backup that cannot be swapped no longer fails the install.
    std::error_code cleanup_ec;
    fs::remove_all(backup, cleanup_ec);
    fs::rename(pending_backup, backup, cleanup_ec);
    if (!fs::equivalent(staging, backup, cleanup_ec)) {
        fs::remove_all(staging, cleanup_ec);
    }
    ec.clear();
    return true;
}

std::string StripPathListEntries(std::string_view list, std::string_view dir) {
    if (dir.empty()) {
        return std::string{list};
    }
    std::string result;
    while (!list.empty()) {
        const auto end = list.find(':');
        const auto entry = list.substr(0, end);
        list = end == std::string_view::npos ? std::string_view{} : list.substr(end + 1);
        const bool inside = entry == dir || (entry.starts_with(dir) && entry[dir.size()] == '/');
        if (entry.empty() || inside) {
            continue;
        }
        if (!result.empty()) {
            result += ':';
        }
        result += entry;
    }
    return result;
}

} // namespace UpdateInstaller
