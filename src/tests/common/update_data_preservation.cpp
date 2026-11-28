// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>
#include <map>

#include "frontend_common/update/crypto.h"
#include "frontend_common/update/install_state.h"
#include "frontend_common/update_installer.h"

namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path;
    TempDir(std::string_view prefix = "zenchii-upd-data-") {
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

void Write(const fs::path& p, std::string_view data) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

std::string Read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string Sha256Hex(std::string_view data) {
    auto d = UpdateCrypto::Sha256(std::span<const u8>(reinterpret_cast<const u8*>(data.data()), data.size()));
    REQUIRE(d);
    return UpdateCrypto::ToHex(*d);
}

std::map<std::string, std::string> Inventory(const fs::path& root) {
    std::map<std::string, std::string> inv;
    std::error_code ec;
    if (!fs::exists(root, ec)) return inv;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        auto rel = fs::relative(it->path(), root, ec).generic_string();
        inv[rel] = Sha256Hex(Read(it->path()));
    }
    return inv;
}

void PopulateUserData(const fs::path& root) {
    Write(root / "saves" / "slot1.sav", "SAVE1-DATA");
    Write(root / "nand" / "system" / "save.bin", "NAND-SAVE");
    Write(root / "sdmc" / "Nintendo" / "file.bin", "SDMC");
    Write(root / "keys" / "prod.keys", "KEYS-DO-NOT-TOUCH");
    Write(root / "config" / "qt-config.ini", "config=1");
    Write(root / "shader" / "cache.bin", "SHADER");
    Write(root / "load" / "mods" / "mod.ips", "MOD");
    Write(root / "input" / "profile.ini", "INPUT");
    Write(root / "log" / "app.log", "LOG");
}

UpdateInstaller::InstallOptions MkOpts(const std::vector<std::pair<std::string, std::string>>& files, std::string tx) {
    UpdateInstaller::InstallOptions o;
    o.transaction_id = std::move(tx);
    o.target_version = "0.2.0";
    o.previous_version = "0.1.0";
    o.channel = "stable";
    o.require_expected_hashes = true;
    o.allow_unexpected_files = false;
    for (auto& [p, c] : files) {
        o.expected_file_hashes.emplace_back(p, Sha256Hex(c));
        o.expected_file_sizes.emplace_back(p, static_cast<u64>(c.size()));
    }
    return o;
}

} // namespace

TEST_CASE("Data preservation: portable user and APPDATA fixtures untouched across update scenarios", "[update][data][preservation]") {
    TempDir td;
    const auto install = td.path / "install";
    const auto staging = td.path / "staging";
    const auto appdata = td.path / "appdata-lichii"; // isolated fixture representing %APPDATA%\lichii
    fs::create_directories(install);
    fs::create_directories(staging);
    fs::create_directories(appdata);

    // Populate fixtures
    PopulateUserData(install / "user");
    PopulateUserData(appdata);

    // Install baseline app files
    Write(install / "Zenchii.exe", "old-exe");
    Write(install / "qt.conf", "old");

    const auto user_before = Inventory(install / "user");
    const auto appdata_before = Inventory(appdata);
    REQUIRE_FALSE(user_before.empty());
    REQUIRE(user_before == appdata_before); // same fixture contents

    // Successful update + commit
    {
        Write(staging / "Zenchii.exe", "new-exe");
        Write(staging / "qt.conf", "new");
        auto opts = MkOpts({{"Zenchii.exe", "new-exe"}, {"qt.conf", "new"}}, "txn-ok");
        REQUIRE(UpdateInstaller::InstallTransactional(staging, install, opts).success);
        CHECK(Inventory(install / "user") == user_before);
        CHECK(Inventory(appdata) == appdata_before);
        REQUIRE(UpdateInstaller::WriteHealthAck(install, "txn-ok", "0.2.0"));
        REQUIRE(UpdateInstaller::RecoverPending(install).success);
        CHECK(Read(install / "Zenchii.exe") == "new-exe");
        CHECK(Inventory(install / "user") == user_before);
        CHECK(Inventory(appdata) == appdata_before);
    }

    // Failed update (hash mismatch) - should not alter user/appdata
    {
        TempDir td2;
        const auto s2 = td2.path / "staging"; const auto i2 = td2.path / "install";
        const auto a2 = td2.path / "appdata";
        fs::create_directories(s2); fs::create_directories(i2); fs::copy(appdata, a2, fs::copy_options::recursive);
        fs::copy(install / "user", i2 / "user", fs::copy_options::recursive);
        Write(i2 / "Zenchii.exe", "old-exe");
        Write(s2 / "Zenchii.exe", "tampered");
        auto opts = MkOpts({{"Zenchii.exe", "expected"}}, "txn-fail");
        auto r = UpdateInstaller::InstallTransactional(s2, i2, opts);
        CHECK_FALSE(r.success);
        CHECK(Inventory(i2 / "user") == user_before);
        CHECK(Inventory(a2) == appdata_before);
        CHECK(Read(i2 / "Zenchii.exe") == "old-exe");
    }

    // Auto rollback on missing ack / recovery
    {
        TempDir td3;
        const auto s3 = td3.path / "staging"; const auto i3 = td3.path / "install";
        const auto a3 = td3.path / "appdata";
        fs::create_directories(s3); fs::create_directories(i3); fs::copy(appdata, a3, fs::copy_options::recursive);
        fs::copy(install / "user", i3 / "user", fs::copy_options::recursive);
        Write(i3 / "Zenchii.exe", "old-exe");
        Write(s3 / "Zenchii.exe", "new-exe");
        auto opts = MkOpts({{"Zenchii.exe", "new-exe"}}, "txn-rb");
        REQUIRE(UpdateInstaller::InstallTransactional(s3, i3, opts).success);
        CHECK(Read(i3 / "Zenchii.exe") == "new-exe");
        auto rec = UpdateInstaller::RecoverPending(i3); // no ack -> rollback
        REQUIRE(rec.success);
        CHECK(Read(i3 / "Zenchii.exe") == "old-exe");
        CHECK(Inventory(i3 / "user") == user_before);
        CHECK(Inventory(a3) == appdata_before);
    }

    // Manual rollback
    {
        TempDir td4;
        const auto s4 = td4.path / "staging"; const auto i4 = td4.path / "install";
        const auto a4 = td4.path / "appdata";
        fs::create_directories(s4); fs::create_directories(i4); fs::copy(appdata, a4, fs::copy_options::recursive);
        fs::copy(install / "user", i4 / "user", fs::copy_options::recursive);
        Write(i4 / "Zenchii.exe", "old-exe");
        Write(s4 / "Zenchii.exe", "new-exe");
        auto opts = MkOpts({{"Zenchii.exe", "new-exe"}}, "txn-manual");
        REQUIRE(UpdateInstaller::InstallTransactional(s4, i4, opts).success);
        REQUIRE(UpdateInstaller::WriteHealthAck(i4, "txn-manual", "0.2.0"));
        REQUIRE(UpdateInstaller::RecoverPending(i4).success); // commit
        CHECK(Read(i4 / "Zenchii.exe") == "new-exe");
        // Now simulate manual rollback by restoring backup if present - RollbackToBackup expects backup; after commit backup removed.
        // For manual rollback test, create a backup state: install another update then rollback before ack.
        TempDir td4b;
        const auto s4b = td4b.path / "staging"; fs::create_directories(s4b);
        Write(s4b / "Zenchii.exe", "newer-exe");
        auto opts2 = MkOpts({{"Zenchii.exe", "newer-exe"}}, "txn-manual-rb");
        REQUIRE(UpdateInstaller::InstallTransactional(s4b, i4, opts2).success);
        auto rb = UpdateInstaller::RollbackToBackup(i4);
        REQUIRE(rb.success);
        CHECK(Read(i4 / "Zenchii.exe") == "new-exe");
        CHECK(Inventory(i4 / "user") == user_before);
        CHECK(Inventory(a4) == appdata_before);
    }
}
