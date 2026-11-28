// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>
#include <map>
#include <span>
#include <array>
#include <algorithm>

#include <windows.h>

#include <zlib.h>

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include "frontend_common/update/archive.h"
#include "frontend_common/update/crypto.h"
#include "frontend_common/update/install_state.h"
#include "frontend_common/update/journal.h"
#include "frontend_common/update/manifest.h"
#include "frontend_common/update/verify.h"
#include "frontend_common/update_installer.h"
#include "tests/common/updater_test_process.h"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

struct TempDir {
    fs::path path;
    explicit TempDir(std::string_view prefix = "zenchii-e2e-") {
        std::mt19937_64 rng{std::random_device{}()};
        for (int i = 0; i < 100; ++i) {
            auto p = fs::temp_directory_path() / (std::string(prefix) + std::to_string(rng()));
            std::error_code ec;
            if (fs::create_directories(p, ec)) { path = p; return; }
        }
        path = fs::temp_directory_path() / (std::string(prefix) + "fallback");
        fs::create_directories(path);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
};

void Write(const fs::path& p, std::span<const u8> data) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}
void Write(const fs::path& p, std::string_view s) {
    Write(p, std::span<const u8>(reinterpret_cast<const u8*>(s.data()), s.size()));
}
std::string ReadStr(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
std::vector<u8> ReadBytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::vector<u8>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
std::string Sha256Hex(std::span<const u8> data) {
    auto d = UpdateCrypto::Sha256(data);
    REQUIRE(d);
    return UpdateCrypto::ToHex(*d);
}
std::string Sha256Hex(std::string_view s) {
    return Sha256Hex(std::span<const u8>(reinterpret_cast<const u8*>(s.data()), s.size()));
}
std::map<std::string, std::string> Inventory(const fs::path& root) {
    std::map<std::string, std::string> inv;
    std::error_code ec;
    if (!fs::exists(root, ec)) return inv;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        inv[fs::relative(it->path(), root, ec).generic_string()] = Sha256Hex(ReadStr(it->path()));
    }
    return inv;
}

struct KeyPair {
    std::array<u8, 32> pub{};
    std::vector<u8> priv_pkcs8;
    std::string pub_hex;
};

KeyPair GenEd25519() {
    KeyPair k;
    EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr);
    REQUIRE(ctx != nullptr);
    REQUIRE(EVP_PKEY_keygen_init(ctx) == 1);
    EVP_PKEY* pkey = nullptr;
    REQUIRE(EVP_PKEY_keygen(ctx, &pkey) == 1);
    EVP_PKEY_CTX_free(ctx);
    size_t publen = k.pub.size();
    REQUIRE(EVP_PKEY_get_raw_public_key(pkey, k.pub.data(), &publen) == 1);
    REQUIRE(publen == k.pub.size());
    int len = i2d_PrivateKey(pkey, nullptr);
    REQUIRE(len > 0);
    k.priv_pkcs8.resize(static_cast<size_t>(len));
    unsigned char* ptr = k.priv_pkcs8.data();
    REQUIRE(i2d_PrivateKey(pkey, &ptr) == len);
    EVP_PKEY_free(pkey);
    k.pub_hex = UpdateCrypto::ToHex(k.pub);
    return k;
}

std::vector<u8> SignEd25519(const KeyPair& k, std::span<const u8> msg) {
    const unsigned char* p = k.priv_pkcs8.data();
    EVP_PKEY* pkey = d2i_PrivateKey(EVP_PKEY_ED25519, nullptr, &p, static_cast<long>(k.priv_pkcs8.size()));
    REQUIRE(pkey != nullptr);
    EVP_MD_CTX* mctx = EVP_MD_CTX_new();
    REQUIRE(mctx != nullptr);
    REQUIRE(EVP_DigestSignInit(mctx, nullptr, nullptr, nullptr, pkey) == 1);
    size_t siglen = 64;
    std::vector<u8> sig(siglen);
    REQUIRE(EVP_DigestSign(mctx, sig.data(), &siglen, msg.data(), msg.size()) == 1);
    sig.resize(siglen);
    EVP_MD_CTX_free(mctx);
    EVP_PKEY_free(pkey);
    return sig;
}

void CreateZipRaw(const fs::path& zip_path, const std::vector<std::pair<std::string, std::string>>& entries) {
    auto le16 = [](u16 v) { return std::string{char(v & 0xff), char((v >> 8) & 0xff)}; };
    auto le32 = [](u32 v) { return std::string{char(v & 0xff), char((v >> 8) & 0xff), char((v >> 16) & 0xff), char((v >> 24) & 0xff)}; };
    std::string locals, central;
    u32 offset = 0;
    for (const auto& [name, content] : entries) {
        const std::string& data = content;
        u32 crc = crc32(0L, Z_NULL, 0);
        crc = crc32(crc, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size()));
        std::string local;
        local += le32(0x04034b50); local += le16(20); local += le16(0); local += le16(0);
        local += le16(0); local += le16(0); local += le32(crc);
        local += le32(static_cast<u32>(data.size())); local += le32(static_cast<u32>(data.size()));
        local += le16(static_cast<u16>(name.size())); local += le16(0); local += name; local += data;
        std::string cent;
        cent += le32(0x02014b50); cent += le16(20); cent += le16(20); cent += le16(0); cent += le16(0);
        cent += le16(0); cent += le16(0); cent += le32(crc);
        cent += le32(static_cast<u32>(data.size())); cent += le32(static_cast<u32>(data.size()));
        cent += le16(static_cast<u16>(name.size())); cent += le16(0); cent += le16(0); cent += le16(0); cent += le16(0);
        cent += le32(0); cent += le32(offset); cent += name;
        offset += static_cast<u32>(local.size());
        locals += local; central += cent;
    }
    std::string eocd;
    eocd += le32(0x06054b50); eocd += le16(0); eocd += le16(0);
    eocd += le16(static_cast<u16>(entries.size())); eocd += le16(static_cast<u16>(entries.size()));
    eocd += le32(static_cast<u32>(central.size())); eocd += le32(static_cast<u32>(locals.size())); eocd += le16(0);
    std::ofstream out(zip_path, std::ios::binary | std::ios::trunc);
    out << locals << central << eocd;
}

struct SignedUpdate {
    fs::path archive;
    std::vector<u8> manifest_bytes;
    std::vector<u8> manifest_sig;
    std::vector<u8> trust_bytes;
    std::vector<u8> trust_sig;
    json manifest_json;
};

SignedUpdate MakeSignedUpdate(const fs::path& dir, const std::string& version, const std::string& tag,
                              const std::vector<std::pair<std::string, std::string>>& files, const KeyPair& key) {
    SignedUpdate su;
    fs::create_directories(dir);
    su.archive = dir / ("zenchii-" + tag + ".zip");
    CreateZipRaw(su.archive, files);
    const auto archive_bytes = ReadBytes(su.archive);

    json files_json = json::array();
    for (auto& [name, content] : files) {
        files_json.push_back({{"path", name}, {"size", content.size()}, {"sha256", Sha256Hex(content)}});
    }
    su.manifest_json = {
        {"schema_version", 1}, {"product", "zenchii"}, {"version", version}, {"tag", tag},
        {"channel", "stable"}, {"platform", "windows-x64"}, {"min_updater_version", "0.2.0"},
        {"key_id", "test-key-1"},
        {"asset", {{"name", su.archive.filename().string()}, {"size", archive_bytes.size()},
                   {"sha256", Sha256Hex(archive_bytes)},
                   {"url", "file:///" + su.archive.generic_string()}}},
        {"files", files_json}
    };
    auto mstr = su.manifest_json.dump(2);
    su.manifest_bytes.assign(mstr.begin(), mstr.end());
    su.manifest_sig = SignEd25519(key, std::span<const u8>(su.manifest_bytes.data(), su.manifest_bytes.size()));

    json trust = {{"schema_version", 1}, {"product", "zenchii"}, {"version", 1},
                  {"keys", json::array({{{"key_id", "test-key-1"}, {"public_key", key.pub_hex}, {"revoked", false}}})}};
    auto tstr = trust.dump(2);
    su.trust_bytes.assign(tstr.begin(), tstr.end());
    su.trust_sig = SignEd25519(key, std::span<const u8>(su.trust_bytes.data(), su.trust_bytes.size()));
    return su;
}

int RunUpdaterTest(const fs::path& updater_test_exe, const fs::path& staging, const fs::path& install,
                   const fs::path& program, const fs::path& archive, const std::string& txn,
                   const std::string& target, const std::string& prev) {
    std::wstring cmd = L"\"" + updater_test_exe.wstring() + L"\" 99999999 \"" + staging.wstring() + L"\" \"" +
                       install.wstring() + L"\" \"" + program.wstring() + L"\" --txn " +
                       std::wstring(txn.begin(), txn.end()) + L" --target " + std::wstring(target.begin(), target.end()) +
                       L" --previous " + std::wstring(prev.begin(), prev.end()) + L" --channel stable --archive \"" +
                       archive.wstring() + L"\"";
    return UpdaterTestProcess::Run(cmd, install.wstring(), 120000);
}

void PopulateUserData(const fs::path& root) {
    Write(root / "saves" / "slot1.sav", "SAVE1");
    Write(root / "nand" / "system" / "save.bin", "NAND");
    Write(root / "sdmc" / "Nintendo" / "file.bin", "SDMC");
    Write(root / "keys" / "prod.keys", "KEYS");
    Write(root / "config" / "qt-config.ini", "cfg=1");
    Write(root / "shader" / "cache.bin", "SHADER");
    Write(root / "load" / "mods" / "mod.ips", "MOD");
    Write(root / "input" / "profile.ini", "INPUT");
    Write(root / "log" / "app.log", "LOG");
}

} // namespace

TEST_CASE("E2E: signed update installs, health ack commits, bad startup rolls back, manual rollback works", "[update][e2e]") {
    const fs::path updater_test = fs::path("C:/Zenchii/builds/v0.2.0-dev-tests/bin/zenchii-updater-test.exe");
    if (!fs::exists(updater_test)) {
        WARN("zenchii-updater-test.exe not found; skipping E2E");
        return;
    }

    fs::path base = fs::path("C:/Zenchii/reports/v0.2.0/e2e-work");
    std::error_code ec; fs::remove_all(base, ec); fs::create_directories(base, ec);
    struct TD { fs::path path; } td{base};
    const auto install = td.path / "install";
    const auto appdata = td.path / "appdata-lichii"; // isolated non-portable fixture
    const auto staging_root = td.path / "staging";
    const auto mock = td.path / "mock-release";
    fs::create_directories(install);
    fs::create_directories(appdata);
    fs::create_directories(staging_root);
    fs::create_directories(mock);

    // v0.1.0 installation
    Write(install / "Zenchii.exe", "V1-EXE");
    Write(install / "qt.conf", "V1-QT");
    PopulateUserData(install / "user");
    PopulateUserData(appdata);
    const auto user_before = Inventory(install / "user");
    const auto appdata_before = Inventory(appdata);

    // Create signed v0.2.0 update
    KeyPair key = GenEd25519();
    auto su = MakeSignedUpdate(mock, "0.2.0", "v0.2.0", {{"Zenchii.exe", "V2-EXE"}, {"qt.conf", "V2-QT"}}, key);

    // Stage as updater expects
    const auto staging = staging_root / "txn1";
    fs::create_directories(staging);
    Write(staging / "manifest.json", std::span<const u8>(su.manifest_bytes.data(), su.manifest_bytes.size()));
    Write(staging / "manifest.json.sig", std::span<const u8>(su.manifest_sig.data(), su.manifest_sig.size()));
    Write(staging / "trust-store.json", std::span<const u8>(su.trust_bytes.data(), su.trust_bytes.size()));
    Write(staging / "trust-store.json.sig", std::span<const u8>(su.trust_sig.data(), su.trust_sig.size()));
    fs::copy_file(su.archive, staging / su.archive.filename(), fs::copy_options::overwrite_existing);

    // Healthy app: exits 0; health ack is pre-written to simulate successful startup confirmation.
    const auto healthy_app = td.path / "healthy.cmd";
    {
        std::ofstream out(healthy_app);
        out << "@echo off\r\nexit /b 0\r\n";
    }
    // Failing app: exits 1, no health ack -> updater should auto-rollback.
    const auto failing_app = td.path / "failing.cmd";
    {
        std::ofstream out(failing_app);
        out << "@echo off\r\nexit /b 1\r\n";
    }

    // --- Successful update: pre-write health ack, updater sees it and commits ---
    REQUIRE(UpdateInstaller::WriteHealthAck(install, "txn1", "0.2.0"));
    int rc = RunUpdaterTest(updater_test, staging, install, healthy_app, staging / su.archive.filename(), "txn1", "0.2.0", "0.1.0");
    INFO("updater log: " << ReadStr(install / ".zenchii-updater" / "updater.log"));
    CHECK(rc == 0);
    CHECK(ReadStr(install / "Zenchii.exe") == "V2-EXE");
    CHECK(ReadStr(install / "qt.conf") == "V2-QT");
    CHECK(Inventory(install / "user") == user_before);
    CHECK(Inventory(appdata) == appdata_before);

    // --- Forced startup failure: no ack, app exits 1 -> auto rollback to V2? (current committed is V2) ---
    // Install v0.2.1, but failing app and no ack => rollback to V2
    auto su_fail = MakeSignedUpdate(mock / "fail", "0.2.1", "v0.2.1-fail", {{"Zenchii.exe", "V21-BAD"}, {"qt.conf", "V21-BAD"}}, key);
    const auto staging_fail = staging_root / "txn-fail";
    fs::create_directories(staging_fail);
    Write(staging_fail / "manifest.json", std::span<const u8>(su_fail.manifest_bytes.data(), su_fail.manifest_bytes.size()));
    Write(staging_fail / "manifest.json.sig", std::span<const u8>(su_fail.manifest_sig.data(), su_fail.manifest_sig.size()));
    Write(staging_fail / "trust-store.json", std::span<const u8>(su_fail.trust_bytes.data(), su_fail.trust_bytes.size()));
    Write(staging_fail / "trust-store.json.sig", std::span<const u8>(su_fail.trust_sig.data(), su_fail.trust_sig.size()));
    fs::copy_file(su_fail.archive, staging_fail / su_fail.archive.filename(), fs::copy_options::overwrite_existing);
    // Ensure no stale ack for this txn
    fs::remove(UpdateInstallState::HealthAckPath(install), ec);
    rc = RunUpdaterTest(updater_test, staging_fail, install, failing_app, staging_fail / su_fail.archive.filename(), "txn-fail", "0.2.1", "0.2.0");
    const auto rollback_log = ReadStr(install / ".zenchii-updater" / "updater.log");
    INFO("updater log: " << rollback_log);
    CHECK(rc != 0); // updater reports rollback/failure
    CHECK(rollback_log.find("Health check failed; rolling back") != std::string::npos);
    CHECK(rollback_log.find("Rollback after health failure: Rollback completed") != std::string::npos);
    CHECK(rollback_log.find("Rollback after health failure: Rollback failed") == std::string::npos);
    CHECK(ReadStr(install / "Zenchii.exe") == "V2-EXE");
    CHECK(ReadStr(install / "qt.conf") == "V2-QT");
    CHECK(Inventory(install / "user") == user_before);
    CHECK(Inventory(appdata) == appdata_before);
    const auto rollback_journal =
        UpdateInstaller::LoadJournal(UpdateInstallState::JournalPath(install));
    REQUIRE(rollback_journal.has_value());
    CHECK(rollback_journal->state == "RolledBack");
    std::error_code rollback_backup_ec;
    CHECK(!fs::exists(fs::path(rollback_journal->backup_dir), rollback_backup_ec));

    // --- Manual rollback after successful install ---
    auto su2 = MakeSignedUpdate(mock / "2", "0.2.1", "v0.2.1", {{"Zenchii.exe", "V21-EXE"}, {"qt.conf", "V21-QT"}}, key);
    const auto staging2 = staging_root / "txn2";
    fs::create_directories(staging2);
    Write(staging2 / "manifest.json", std::span<const u8>(su2.manifest_bytes.data(), su2.manifest_bytes.size()));
    Write(staging2 / "manifest.json.sig", std::span<const u8>(su2.manifest_sig.data(), su2.manifest_sig.size()));
    Write(staging2 / "trust-store.json", std::span<const u8>(su2.trust_bytes.data(), su2.trust_bytes.size()));
    Write(staging2 / "trust-store.json.sig", std::span<const u8>(su2.trust_sig.data(), su2.trust_sig.size()));
    fs::copy_file(su2.archive, staging2 / su2.archive.filename(), fs::copy_options::overwrite_existing);
    fs::remove(UpdateInstallState::HealthAckPath(install), ec);
    REQUIRE(UpdateInstaller::WriteHealthAck(install, "txn2", "0.2.1"));
    rc = RunUpdaterTest(updater_test, staging2, install, healthy_app, staging2 / su2.archive.filename(), "txn2", "0.2.1", "0.2.0");
    INFO("updater log: " << ReadStr(install / ".zenchii-updater" / "updater.log"));
    CHECK(rc == 0);
    CHECK(ReadStr(install / "Zenchii.exe") == "V21-EXE");

    // Manual rollback: use updater-test --rollback. It needs program arg; use healthy_app.
    {
        std::wstring cmd = L"\"" + updater_test.wstring() + L"\" 99999999 \"" + staging2.wstring() + L"\" \"" +
                           install.wstring() + L"\" \"" + healthy_app.wstring() + L"\" --rollback";
        const int code = UpdaterTestProcess::Run(cmd, install.wstring(), 120000);
        CHECK(code == 0);
    }
    CHECK(ReadStr(install / "Zenchii.exe") == "V2-EXE");
    CHECK(Inventory(install / "user") == user_before);
    CHECK(Inventory(appdata) == appdata_before);
}
