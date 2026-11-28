// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend_common/update/journal.h"

#include <chrono>
#include <fstream>
#include <memory>
#include <random>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

#include <openssl/evp.h>

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include "frontend_common/update/crypto.h"

namespace fs = std::filesystem;

namespace UpdateInstaller {

std::optional<TransactionJournal> LoadJournal(const fs::path& path) {
    std::error_code ec;
    if (!fs::exists(path, ec) || ec) {
        return std::nullopt;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    const std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto j = nlohmann::json::parse(content, nullptr, false, true);
    if (j.is_discarded() || !j.is_object()) {
        return std::nullopt;
    }
    TransactionJournal tj;
    try {
        tj.schema_version = j.value("schema_version", 1);
        tj.transaction_id = j.value("transaction_id", "");
        tj.state = j.value("state", "");
        tj.install_dir = j.value("install_dir", "");
        tj.staging_dir = j.value("staging_dir", "");
        tj.backup_dir = j.value("backup_dir", "");
        tj.target_version = j.value("target_version", "");
        tj.previous_version = j.value("previous_version", "");
        tj.channel = j.value("channel", "");
        tj.asset_name = j.value("asset_name", "");
        tj.asset_size = j.value("asset_size", u64{0});
        tj.asset_sha256 = j.value("asset_sha256", "");
        tj.manifest_sha256 = j.value("manifest_sha256", "");
        tj.failure_reason = j.value("failure_reason", "");
        tj.created_at_unix = j.value("created_at_unix", u64{0});
        tj.updated_at_unix = j.value("updated_at_unix", u64{0});
        if (j.contains("files") && j["files"].is_array()) {
            for (const auto& f : j["files"]) {
                if (!f.is_object()) continue;
                JournalFile jf;
                jf.relative_path = f.value("relative_path", "");
                jf.had_original = f.value("had_original", false);
                jf.replaced = f.value("replaced", false);
                jf.removed = f.value("removed", false);
                jf.original_sha256 = f.value("original_sha256", "");
                jf.new_sha256 = f.value("new_sha256", "");
                jf.original_size = f.value("original_size", u64{0});
                jf.new_size = f.value("new_size", u64{0});
                tj.files.push_back(std::move(jf));
            }
        }
        if (j.contains("previous_manifest") && j["previous_manifest"].is_array()) {
            for (const auto& entry : j["previous_manifest"]) {
                if (entry.is_string()) {
                    tj.previous_manifest.push_back(entry.get<std::string>());
                }
            }
        }
    } catch (...) {
        return std::nullopt;
    }
    if (tj.transaction_id.empty() || tj.state.empty()) {
        return std::nullopt;
    }
    return tj;
}

namespace {

bool FlushFileToDisk(const fs::path& path) {
#ifdef _WIN32
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    const BOOL ok = FlushFileBuffers(h);
    CloseHandle(h);
    return ok == TRUE;
#else
    int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) return false;
    const bool ok = ::fsync(fd) == 0;
    ::close(fd);
    return ok;
#endif
}

bool FlushDirectoryToDisk(const fs::path& dir) {
#ifdef _WIN32
    HANDLE h = CreateFileW(dir.c_str(), FILE_LIST_DIRECTORY,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    const BOOL ok = FlushFileBuffers(h);
    CloseHandle(h);
    return ok == TRUE;
#else
    int fd = ::open(dir.c_str(), O_DIRECTORY | O_RDONLY);
    if (fd < 0) return false;
    const bool ok = ::fsync(fd) == 0;
    ::close(fd);
    return ok;
#endif
}

} // namespace

bool SaveJournal(const fs::path& path, const TransactionJournal& journal) {
    nlohmann::json j;
    j["schema_version"] = journal.schema_version;
    j["transaction_id"] = journal.transaction_id;
    j["state"] = journal.state;
    j["install_dir"] = journal.install_dir;
    j["staging_dir"] = journal.staging_dir;
    j["backup_dir"] = journal.backup_dir;
    j["target_version"] = journal.target_version;
    j["previous_version"] = journal.previous_version;
    j["channel"] = journal.channel;
    j["asset_name"] = journal.asset_name;
    j["asset_size"] = journal.asset_size;
    j["asset_sha256"] = journal.asset_sha256;
    j["manifest_sha256"] = journal.manifest_sha256;
    j["failure_reason"] = journal.failure_reason;
    j["created_at_unix"] = journal.created_at_unix;
    j["updated_at_unix"] = journal.updated_at_unix;
    j["files"] = nlohmann::json::array();
    for (const auto& f : journal.files) {
        j["files"].push_back({{"relative_path", f.relative_path},
                              {"had_original", f.had_original},
                              {"replaced", f.replaced},
                              {"removed", f.removed},
                              {"original_sha256", f.original_sha256},
                              {"new_sha256", f.new_sha256},
                              {"original_size", f.original_size},
                              {"new_size", f.new_size}});
    }
    j["previous_manifest"] = journal.previous_manifest;

    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec) return false;
    const auto tmp = fs::path(path).concat(".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        const auto s = j.dump(2);
        out.write(s.data(), static_cast<std::streamsize>(s.size()));
        out.flush();
        if (!out.good()) {
            return false;
        }
    }
    // Durability: flush temp file contents before atomic rename. Windows FlushFileBuffers
    // provides best-effort durability; power-loss guarantees depend on storage hardware/write cache.
    if (!FlushFileToDisk(tmp)) {
        fs::remove(tmp, ec);
        return false;
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    // Flush directory metadata where supported; not fatal if unsupported.
    (void)FlushDirectoryToDisk(path.parent_path());
    return true;
}

std::string MakeTransactionId() {
    static std::mt19937_64 rng{std::random_device{}()};
    const auto now = static_cast<u64>(
        std::chrono::system_clock::now().time_since_epoch().count());
    return fmt::format("txn-{:016x}-{:016x}", now, rng());
}

std::optional<std::string> Sha256FileHex(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::vector<u8> buf(1024 * 1024);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!ctx || EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) != 1) {
        return std::nullopt;
    }
    while (in) {
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        const auto got = in.gcount();
        if (got > 0 && EVP_DigestUpdate(ctx.get(), buf.data(), static_cast<size_t>(got)) != 1) {
            return std::nullopt;
        }
    }
    UpdateCrypto::Sha256Digest digest{};
    unsigned int len = 0;
    if (EVP_DigestFinal_ex(ctx.get(), digest.data(), &len) != 1 || len != digest.size()) {
        return std::nullopt;
    }
    return UpdateCrypto::ToHex(digest);
}

} // namespace UpdateInstaller
