// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include <zlib.h>

#include "frontend_common/update/archive.h"
#include "frontend_common/update/crypto.h"

namespace fs = std::filesystem;
using UpdateManifest::ManifestFile;

namespace {

struct TempDir {
    fs::path path;
    TempDir() {
        std::mt19937_64 rng{std::random_device{}()};
        for (int i = 0; i < 100; ++i) {
            auto p = fs::temp_directory_path() / ("zenchii-upd-arch-" + std::to_string(rng()));
            std::error_code ec;
            if (fs::create_directories(p, ec)) { path = p; return; }
        }
        path = fs::temp_directory_path() / "zenchii-upd-arch-fallback";
        fs::create_directories(path);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
};

std::string Sha256Hex(std::string_view data) {
    auto d = UpdateCrypto::Sha256(std::span<const u8>(reinterpret_cast<const u8*>(data.data()), data.size()));
    REQUIRE(d);
    return UpdateCrypto::ToHex(*d);
}

struct RawZipEntry {
    std::string name;
    std::string content;
    u32 external_fa = 0;
    u16 version_made_by = 20;
};

void CreateZipRaw(const fs::path& zip_path, const std::vector<RawZipEntry>& entries) {
    auto le16 = [](u16 v) { return std::string{char(v & 0xff), char((v >> 8) & 0xff)}; };
    auto le32 = [](u32 v) {
        return std::string{char(v & 0xff), char((v >> 8) & 0xff), char((v >> 16) & 0xff), char((v >> 24) & 0xff)};
    };
    std::string locals;
    std::string central;
    u32 offset = 0;
    for (const auto& e : entries) {
        const std::string& data = e.content;
        u32 crc = crc32(0L, Z_NULL, 0);
        crc = crc32(crc, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size()));
        std::string local;
        local += le32(0x04034b50);
        local += le16(20); local += le16(0); local += le16(0);
        local += le16(0); local += le16(0);
        local += le32(crc);
        local += le32(static_cast<u32>(data.size()));
        local += le32(static_cast<u32>(data.size()));
        local += le16(static_cast<u16>(e.name.size()));
        local += le16(0);
        local += e.name;
        local += data;

        std::string cent;
        cent += le32(0x02014b50);
        cent += le16(e.version_made_by);
        cent += le16(20); cent += le16(0); cent += le16(0);
        cent += le16(0); cent += le16(0);
        cent += le32(crc);
        cent += le32(static_cast<u32>(data.size()));
        cent += le32(static_cast<u32>(data.size()));
        cent += le16(static_cast<u16>(e.name.size()));
        cent += le16(0); cent += le16(0); cent += le16(0); cent += le16(0);
        cent += le32(e.external_fa);
        cent += le32(offset);
        cent += e.name;

        offset += static_cast<u32>(local.size());
        locals += local;
        central += cent;
    }
    std::string eocd;
    eocd += le32(0x06054b50);
    eocd += le16(0); eocd += le16(0);
    eocd += le16(static_cast<u16>(entries.size()));
    eocd += le16(static_cast<u16>(entries.size()));
    eocd += le32(static_cast<u32>(central.size()));
    eocd += le32(static_cast<u32>(locals.size()));
    eocd += le16(0);
    std::ofstream out(zip_path, std::ios::binary | std::ios::trunc);
    out << locals << central << eocd;
}

void CreateZip(const fs::path& zip_path, const std::vector<std::pair<std::string, std::string>>& entries) {
    std::vector<RawZipEntry> raw;
    for (auto& [n, c] : entries) raw.push_back({n, c, 0, 20});
    CreateZipRaw(zip_path, raw);
}

} // namespace

TEST_CASE("Archive extraction accepts valid manifest-bound zip", "[update][archive]") {
    TempDir td;
    const auto zip = td.path / "ok.zip";
    const std::string content = "hello";
    CreateZip(zip, {{"Zenchii.exe", content}});
    ManifestFile mf;
    mf.path = "Zenchii.exe"; mf.size = content.size(); mf.sha256_hex = Sha256Hex(content);
    const auto out = td.path / "out";
    fs::create_directories(out);
    auto r = UpdateArchive::ExtractZipSecure(zip, out, {mf});
    REQUIRE(r.ok);
    CHECK(fs::exists(out / "Zenchii.exe"));
}

TEST_CASE("Archive extraction rejects traversal/absolute/ADS/device paths", "[update][archive][security]") {
    const char* bads[] = {"../evil.exe", "..\\evil.exe", "/evil.exe", "C:/evil.exe", "C:\\evil.exe",
                          "sub/../../evil.exe", "Zenchii.exe:stream", "a/../b.exe", "CON", "NUL.txt", "com1"};
    for (const char* bad : bads) {
        TempDir td;
        const auto zip = td.path / "bad.zip";
        CreateZip(zip, {{bad, "x"}});
        ManifestFile mf; mf.path = "Zenchii.exe"; mf.size = 1; mf.sha256_hex = Sha256Hex("x");
        auto r = UpdateArchive::ExtractZipSecure(zip, td.path / "out", {mf});
        CHECK_FALSE(r.ok);
    }
}

TEST_CASE("Archive extraction rejects duplicate entries", "[update][archive][security]") {
    TempDir td;
    const auto zip = td.path / "dup.zip";
    CreateZipRaw(zip, {{"Zenchii.exe", "a", 0, 20}, {"Zenchii.exe", "b", 0, 20}});
    ManifestFile mf; mf.path = "Zenchii.exe"; mf.size = 1; mf.sha256_hex = Sha256Hex("a");
    auto r = UpdateArchive::ExtractZipSecure(zip, td.path / "out", {mf});
    CHECK_FALSE(r.ok);
}

TEST_CASE("Archive extraction rejects unexpected and missing files", "[update][archive][security]") {
    TempDir td;
    const auto zip = td.path / "bad.zip";
    CreateZip(zip, {{"Zenchii.exe", "a"}, {"extra.dll", "b"}});
    ManifestFile mf; mf.path = "Zenchii.exe"; mf.size = 1; mf.sha256_hex = Sha256Hex("a");
    auto r = UpdateArchive::ExtractZipSecure(zip, td.path / "out", {mf});
    CHECK_FALSE(r.ok);

    TempDir td2;
    const auto zip2 = td2.path / "bad2.zip";
    CreateZip(zip2, {{"Zenchii.exe", "a"}});
    ManifestFile mf2; mf2.path = "Zenchii.exe"; mf2.size = 1; mf2.sha256_hex = Sha256Hex("a");
    ManifestFile mf3; mf3.path = "missing.dll"; mf3.size = 1; mf3.sha256_hex = Sha256Hex("b");
    auto r2 = UpdateArchive::ExtractZipSecure(zip2, td2.path / "out", {mf2, mf3});
    CHECK_FALSE(r2.ok);
}

TEST_CASE("Archive extraction rejects size/hash mismatch", "[update][archive][security]") {
    TempDir td;
    const auto zip = td.path / "bad.zip";
    CreateZip(zip, {{"Zenchii.exe", "abc"}});
    ManifestFile mf; mf.path = "Zenchii.exe"; mf.size = 99; mf.sha256_hex = Sha256Hex("abc");
    CHECK_FALSE(UpdateArchive::ExtractZipSecure(zip, td.path / "out1", {mf}).ok);
    mf.size = 3; mf.sha256_hex = Sha256Hex("abd");
    CHECK_FALSE(UpdateArchive::ExtractZipSecure(zip, td.path / "out2", {mf}).ok);
}

TEST_CASE("Archive extraction rejects Unix symlink entries", "[update][archive][security]") {
    TempDir td;
    const auto zip = td.path / "sym.zip";
    CreateZipRaw(zip, {{"Zenchii.exe", "target", (0120777u << 16), static_cast<u16>((3 << 8) | 20)}});
    ManifestFile mf; mf.path = "Zenchii.exe"; mf.size = 6; mf.sha256_hex = Sha256Hex("target");
    auto r = UpdateArchive::ExtractZipSecure(zip, td.path / "out", {mf});
    CHECK_FALSE(r.ok);
}

#ifdef _WIN32
TEST_CASE("Archive extraction rejects Windows reparse attribute entries", "[update][archive][security]") {
    TempDir td;
    const auto zip = td.path / "rp.zip";
    // FILE_ATTRIBUTE_REPARSE_POINT = 0x400
    CreateZipRaw(zip, {{"Zenchii.exe", "content", 0x400u, 20}});
    ManifestFile mf; mf.path = "Zenchii.exe"; mf.size = 7; mf.sha256_hex = Sha256Hex("content");
    auto r = UpdateArchive::ExtractZipSecure(zip, td.path / "out", {mf});
    CHECK_FALSE(r.ok);
}

TEST_CASE("Archive extraction rejects output path through reparse point", "[update][archive][security]") {
    TempDir td;
    const auto out = td.path / "out";
    const auto victim = td.path / "victim";
    fs::create_directories(out);
    fs::create_directories(victim);
    // Create junction out\sub -> victim
    const auto link = out / "sub";
    std::string cmd = "cmd /c mklink /J \"" + link.string() + "\" \"" + victim.string() + "\" >nul";
    const int rc = std::system(cmd.c_str());
    if (rc != 0) {
        WARN("mklink /J unavailable; skipping reparse path test");
        return;
    }
    const auto zip = td.path / "ok.zip";
    CreateZip(zip, {{"sub/Zenchii.exe", "x"}});
    ManifestFile mf; mf.path = "sub/Zenchii.exe"; mf.size = 1; mf.sha256_hex = Sha256Hex("x");
    auto r = UpdateArchive::ExtractZipSecure(zip, out, {mf});
    CHECK_FALSE(r.ok);
    CHECK_FALSE(fs::exists(victim / "Zenchii.exe"));
}
#endif
