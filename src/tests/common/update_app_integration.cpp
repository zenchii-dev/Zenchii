// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Application-integrated update test. This is not a GUI automation test: the Qt frontend opens a
// modal first-run/startup path before it reaches the health-ack code, and the dev Qt bundle has no
// offscreen platform plugin. Instead this harness exercises the real release discovery, signature
// verification, verified download, staging, independent updater verification, secure extraction,
// transactional replacement, health acknowledgement, commit and rollback code paths with a local
// HTTP mock. The replaced binaries are real Zenchii v0.1.0 and v0.2.0 executables; a test-only
// helper stands in for the application process that writes the health acknowledgement.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <windows.h>
#include <winsock2.h>

#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <zlib.h>

#include "common/httplib.h"
#include "common/net/net.h"
#include "frontend_common/update/archive.h"
#include "frontend_common/update/crypto.h"
#include "frontend_common/update/download.h"
#include "frontend_common/update/install_state.h"
#include "frontend_common/update/journal.h"
#include "frontend_common/update/manifest.h"
#include "frontend_common/update/semver.h"
#include "frontend_common/update/trust_config.h"
#include "frontend_common/update/verify.h"
#include "frontend_common/update_checker.h"
#include "tests/common/updater_test_process.h"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr const char* kRepo = "zenchii-dev/Zenchii";
constexpr const char* kApiPath = "/repos/zenchii-dev/Zenchii/releases?per_page=20";
constexpr const char* kApiRoute = "/repos/zenchii-dev/Zenchii/releases";
constexpr const char* kAssetName = "zenchii-windows-x86_64.zip";

struct TempDir {
    fs::path path;
    explicit TempDir(std::string_view prefix) {
        std::mt19937_64 rng{std::random_device{}()};
        for (int i = 0; i < 100; ++i) {
            auto candidate = fs::temp_directory_path() /
                             (std::string(prefix) + std::to_string(rng()));
            std::error_code ec;
            if (fs::create_directories(candidate, ec)) {
                path = candidate;
                return;
            }
        }
        path = fs::temp_directory_path() / (std::string(prefix) + "fallback");
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

std::vector<u8> ReadBytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string ReadString(const fs::path& p) {
    const auto bytes = ReadBytes(p);
    return {bytes.begin(), bytes.end()};
}

void WriteBytes(const fs::path& p, std::span<const u8> bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void WriteString(const fs::path& p, std::string_view text) {
    WriteBytes(p, std::span<const u8>(reinterpret_cast<const u8*>(text.data()), text.size()));
}

std::string Sha256Hex(std::span<const u8> bytes) {
    auto digest = UpdateCrypto::Sha256(bytes);
    REQUIRE(digest.has_value());
    return UpdateCrypto::ToHex(*digest);
}

using FileList = std::vector<std::pair<std::string, std::vector<u8>>>;

void CreateZip(const fs::path& zip_path, const FileList& files) {
    auto le16 = [](u16 v) { return std::string{char(v & 0xff), char((v >> 8) & 0xff)}; };
    auto le32 = [](u32 v) {
        return std::string{char(v & 0xff), char((v >> 8) & 0xff), char((v >> 16) & 0xff),
                           char((v >> 24) & 0xff)};
    };
    std::string locals;
    std::string central;
    u32 offset = 0;
    for (const auto& [name, data] : files) {
        u32 crc = crc32(0L, Z_NULL, 0);
        crc = crc32(crc, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size()));
        std::string local;
        local += le32(0x04034b50);
        local += le16(20) + le16(0) + le16(0) + le16(0) + le16(0) + le32(crc);
        local += le32(static_cast<u32>(data.size())) + le32(static_cast<u32>(data.size()));
        local += le16(static_cast<u16>(name.size())) + le16(0) + name;
        local.append(reinterpret_cast<const char*>(data.data()), data.size());

        std::string cent;
        cent += le32(0x02014b50);
        cent += le16(20) + le16(20) + le16(0) + le16(0) + le16(0) + le16(0) + le32(crc);
        cent += le32(static_cast<u32>(data.size())) + le32(static_cast<u32>(data.size()));
        cent += le16(static_cast<u16>(name.size())) + le16(0) + le16(0) + le16(0) + le16(0);
        cent += le32(0) + le32(offset) + name;

        offset += static_cast<u32>(local.size());
        locals += local;
        central += cent;
    }
    std::string eocd;
    eocd += le32(0x06054b50) + le16(0) + le16(0);
    eocd += le16(static_cast<u16>(files.size())) + le16(static_cast<u16>(files.size()));
    eocd += le32(static_cast<u32>(central.size())) + le32(static_cast<u32>(locals.size())) + le16(0);
    std::error_code ec;
    fs::create_directories(zip_path.parent_path(), ec);
    REQUIRE(!ec);
    std::ofstream out(zip_path, std::ios::binary | std::ios::trunc);
    out << locals << central << eocd;
    REQUIRE(out.good());
}

struct KeyPair {
    std::array<u8, 32> pub{};
    std::vector<u8> priv;
    std::string pub_hex;
};

KeyPair GenerateKey() {
    KeyPair key;
    EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr);
    REQUIRE(ctx != nullptr);
    REQUIRE(EVP_PKEY_keygen_init(ctx) == 1);
    EVP_PKEY* pkey = nullptr;
    REQUIRE(EVP_PKEY_keygen(ctx, &pkey) == 1);
    EVP_PKEY_CTX_free(ctx);
    std::size_t pub_len = key.pub.size();
    REQUIRE(EVP_PKEY_get_raw_public_key(pkey, key.pub.data(), &pub_len) == 1);
    const int len = i2d_PrivateKey(pkey, nullptr);
    REQUIRE(len > 0);
    key.priv.resize(static_cast<size_t>(len));
    unsigned char* ptr = key.priv.data();
    REQUIRE(i2d_PrivateKey(pkey, &ptr) == len);
    EVP_PKEY_free(pkey);
    key.pub_hex = UpdateCrypto::ToHex(key.pub);
    return key;
}

std::vector<u8> Sign(const KeyPair& key, std::span<const u8> message) {
    const unsigned char* ptr = key.priv.data();
    EVP_PKEY* pkey = d2i_PrivateKey(EVP_PKEY_ED25519, nullptr, &ptr,
                                    static_cast<long>(key.priv.size()));
    REQUIRE(pkey != nullptr);
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    REQUIRE(ctx != nullptr);
    REQUIRE(EVP_DigestSignInit(ctx, nullptr, nullptr, nullptr, pkey) == 1);
    std::size_t sig_len = 64;
    std::vector<u8> sig(sig_len);
    REQUIRE(EVP_DigestSign(ctx, sig.data(), &sig_len, message.data(), message.size()) == 1);
    sig.resize(sig_len);
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(pkey);
    return sig;
}

std::string ToHexString(const std::vector<u8>& bytes) {
    return UpdateCrypto::ToHex(std::span<const u8>(bytes.data(), bytes.size()));
}

int FreePort() {
    WSADATA data{};
    REQUIRE(WSAStartup(MAKEWORD(2, 2), &data) == 0);
    SOCKET socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    REQUIRE(socket != INVALID_SOCKET);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    REQUIRE(::bind(socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != SOCKET_ERROR);
    sockaddr_in bound{};
    int length = sizeof(bound);
    REQUIRE(::getsockname(socket, reinterpret_cast<sockaddr*>(&bound), &length) == 0);
    const int port = ntohs(bound.sin_port);
    closesocket(socket);
    WSACleanup();
    return port;
}

struct MockRelease {
    int port{};
    std::string base_url;
    fs::path archive_path;
    json release_json;
    std::map<std::string, std::vector<u8>> responses;
};

MockRelease StartMock(const fs::path& work, const FileList& payload) {
    const auto archive_path = work / "mock" / kAssetName;
    CreateZip(archive_path, payload);
    const auto archive = ReadBytes(archive_path);
    const auto archive_hash = Sha256Hex(archive);

    json files_json = json::array();
    for (const auto& [name, bytes] : payload) {
        files_json.push_back({{"path", name}, {"size", bytes.size()}, {"sha256", Sha256Hex(bytes)}});
    }

    const auto key = GenerateKey();
    json manifest = {
        {"schema_version", 1},
        {"product", "zenchii"},
        {"version", "0.2.0"},
        {"tag", "v0.2.0"},
        {"channel", "early-access"},
        {"platform", "windows-x86_64"},
        {"min_updater_version", "0.2.0"},
        {"key_id", "app-integration-test-key"},
        {"asset", {{"name", kAssetName}, {"size", archive.size()}, {"sha256", archive_hash}}},
        {"files", files_json},
    };
    const auto manifest_text = manifest.dump(2);
    const std::vector<u8> manifest_bytes(manifest_text.begin(), manifest_text.end());
    const auto manifest_sig = Sign(key, manifest_bytes);

    json trust = {
        {"schema_version", 1},
        {"product", "zenchii"},
        {"version", 1},
        {"keys", json::array({{{"key_id", "app-integration-test-key"},
                               {"public_key", key.pub_hex},
                               {"revoked", false}}})},
    };
    const auto trust_text = trust.dump(2);
    const std::vector<u8> trust_bytes(trust_text.begin(), trust_text.end());
    const auto trust_sig = Sign(key, trust_bytes);

    MockRelease mock;
    mock.port = FreePort();
    mock.base_url = "http://127.0.0.1:" + std::to_string(mock.port);
    mock.archive_path = archive_path;
    const std::string asset_base =
        mock.base_url + "/" + kRepo + "/releases/download/v0.2.0/";
    const auto add_asset = [&](const std::string& name, const std::string& digest, u64 size) {
        return json{{"name", name},
                    {"browser_download_url", asset_base + name},
                    {"size", size},
                    {"digest", "sha256:" + digest}};
    };
    mock.release_json = json::array({json{
        {"tag_name", "v0.2.0"},
        {"name", "Zenchii 0.2.0"},
        {"body", "Application-integrated update fixture"},
        {"prerelease", false},
        {"draft", false},
        {"published_at", "2026-11-28T00:00:00Z"},
        {"html_url", mock.base_url + "/zenchii-dev/Zenchii/releases/tag/v0.2.0"},
        {"assets", json::array({add_asset(kAssetName, archive_hash, archive.size()),
                                add_asset(std::string(UpdateTrust::kManifestAssetName),
                                          Sha256Hex(manifest_bytes), manifest_bytes.size()),
                                add_asset(std::string(UpdateTrust::kManifestSignatureAssetName),
                                          ToHexString(manifest_sig), manifest_sig.size()),
                                add_asset(std::string(UpdateTrust::kTrustStoreAssetName),
                                          Sha256Hex(trust_bytes), trust_bytes.size()),
                                add_asset(std::string(UpdateTrust::kTrustStoreSignatureAssetName),
                                          ToHexString(trust_sig), trust_sig.size())})},
    }});

    mock.responses[asset_base + kAssetName] = archive;
    mock.responses[asset_base + std::string(UpdateTrust::kManifestAssetName)] = manifest_bytes;
    mock.responses[asset_base + std::string(UpdateTrust::kManifestSignatureAssetName)] = manifest_sig;
    mock.responses[asset_base + std::string(UpdateTrust::kTrustStoreAssetName)] = trust_bytes;
    mock.responses[asset_base + std::string(UpdateTrust::kTrustStoreSignatureAssetName)] = trust_sig;
    return mock;
}

void ServeMock(const MockRelease& mock, std::atomic<bool>& ready,
               std::atomic<httplib::Server*>& server_ptr) {
    httplib::Server server;
    server_ptr = &server;
    server.Get(kApiRoute, [&](const httplib::Request&, httplib::Response& res) {
        res.set_content(mock.release_json.dump(), "application/json");
    });
    server.Get(R"(/zenchii-dev/Zenchii/releases/download/v0.2.0/(.*))",
               [&](const httplib::Request& req, httplib::Response& res) {
                   const auto url = mock.base_url + req.path;
                   const auto it = mock.responses.find(url);
                   if (it == mock.responses.end()) {
                       res.status = 404;
                       return;
                   }
                   res.set_content(std::string(it->second.begin(), it->second.end()),
                                   "application/octet-stream");
               });
    ready = true;
    server.listen("127.0.0.1", mock.port);
    server_ptr = nullptr;
}

struct MockServer {
    const MockRelease& mock;
    std::atomic<httplib::Server*> server_ptr{nullptr};
    std::atomic<bool> ready{false};
    std::thread thread;

    explicit MockServer(const MockRelease& release)
        : mock(release), thread([this] { ServeMock(mock, ready, server_ptr); }) {}
    ~MockServer() {
        if (auto* server = server_ptr.load(); server != nullptr) {
            server->stop();
        }
        if (thread.joinable()) {
            thread.join();
        }
    }
};

struct TestConfigGuard {
    TestConfigGuard() = default;
    TestConfigGuard(const TestConfigGuard&) = delete;
    TestConfigGuard& operator=(const TestConfigGuard&) = delete;
    ~TestConfigGuard() {
        Common::Net::Test::SetApiHost("https://api.github.com");
        Common::Net::Test::SetAssetHost("https://github.com");
        UpdateChecker::Test::ClearBuildTag();
        SetEnvironmentVariableA("ZENCHII_APP_TEST_STARTUP_FAIL", nullptr);
    }
};

void PopulateUserData(const fs::path& root) {
    WriteString(root / "saves" / "slot1.sav", "SAVE");
    WriteString(root / "nand" / "system" / "save.bin", "NAND");
    WriteString(root / "sdmc" / "Nintendo" / "file.bin", "SDMC");
    WriteString(root / "keys" / "prod.keys", "KEYS");
    WriteString(root / "config" / "qt-config.ini", "cfg=1");
    WriteString(root / "load" / "mods" / "mod.ips", "MOD");
}

std::map<std::string, std::string> Inventory(const fs::path& root) {
    std::map<std::string, std::string> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        out[fs::relative(it->path(), root, ec).generic_string()] = Sha256Hex(ReadBytes(it->path()));
    }
    return out;
}

int RunUpdater(const fs::path& updater, const fs::path& staging, const fs::path& install,
               const fs::path& program, const fs::path& archive, const std::string& txn) {
    std::wstring command = L"\"" + updater.wstring() + L"\" 99999999 \"" + staging.wstring() +
                           L"\" \"" + install.wstring() + L"\" \"" + program.wstring() +
                           L"\" --txn " + std::wstring(txn.begin(), txn.end()) +
                           L" --target 0.2.0 --previous 0.1.0 --channel early-access --archive \"" +
                           archive.wstring() + L"\"";
    return UpdaterTestProcess::Run(command, install.wstring(), 180000);
}

struct IntegrationFixture {
    fs::path root;
    fs::path install;
    fs::path appdata;
    fs::path staging;
    fs::path archive;
    fs::path helper;
    std::map<std::string, std::string> user_before;
};

IntegrationFixture PrepareFixture(const fs::path& base, const fs::path& v1_exe,
                                  const fs::path& helper_exe) {
    IntegrationFixture fixture;
    fixture.root = base;
    fixture.install = base / "install";
    fixture.appdata = base / "appdata-lichii";
    fixture.staging = fixture.install / ".update-staging";
    fixture.archive = fixture.install / ".update-download.zip";
    fixture.helper = fixture.install / "app-update-health-test.exe";
    fs::create_directories(fixture.install);
    fs::create_directories(fixture.appdata);
    fs::create_directories(fixture.staging);

    WriteBytes(fixture.install / "Zenchii.exe", ReadBytes(v1_exe));
    WriteString(fixture.install / "qt.conf", "V1-QT");
    fs::copy_file(helper_exe, fixture.helper, fs::copy_options::overwrite_existing);
    PopulateUserData(fixture.install / "user");
    PopulateUserData(fixture.appdata);
    fixture.user_before = Inventory(fixture.install / "user");
    return fixture;
}

} // namespace

TEST_CASE("App integration: local release discovery through verified install and rollback",
          "[update][app-integration]") {
    const fs::path v1_exe = "C:/Zenchii/builds/v0.2.0-baseline/bin/Zenchii.exe";
    const fs::path v2_exe = "C:/Zenchii/builds/v0.2.0-dev-tests/bin/Zenchii.exe";
    const fs::path updater = "C:/Zenchii/builds/v0.2.0-dev-tests/bin/zenchii-updater-test.exe";
    const fs::path helper_exe = "C:/Zenchii/builds/v0.2.0-dev-tests/bin/app_update_health_helper.exe";
    REQUIRE(fs::exists(v1_exe));
    REQUIRE(fs::exists(v2_exe));
    REQUIRE(fs::exists(updater));
    REQUIRE(fs::exists(helper_exe));

    const fs::path reports = "C:/Zenchii/reports/v0.2.0";
    fs::create_directories(reports);

    TestConfigGuard config_guard;

    for (const bool startup_failure : {true, false}) {
        const std::string label = startup_failure ? "rollback" : "commit";
        TempDir temp("zenchii-app-integration-" + label + "-");
        const FileList payload{{"Zenchii.exe", ReadBytes(v2_exe)},
                               {"qt.conf", std::vector<u8>({'V', '2', '-', 'Q', 'T'})}};

        auto mock = StartMock(temp.path / "release", payload);
        MockServer server{mock};
        for (int i = 0; i < 100 && !server.ready; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        REQUIRE(server.ready.load());

        Common::Net::Test::SetApiHost(mock.base_url);
        Common::Net::Test::SetAssetHost(mock.base_url);
        UpdateChecker::Test::SetBuildTag("0.1.0");

        const auto asset_base = mock.base_url + "/" + kRepo + "/releases/download/v0.2.0/";
        const auto trust_bytes = mock.responses.at(
            asset_base + std::string(UpdateTrust::kTrustStoreAssetName));
        const auto trust_sig = mock.responses.at(
            asset_base + std::string(UpdateTrust::kTrustStoreSignatureAssetName));

        // This is the same entry point the Qt frontend uses after the user accepts an update.
        auto check = UpdateChecker::CheckWithTrust(UpdateChecker::UpdateChannel::EarlyAccess,
                                                    trust_bytes, trust_sig);
        INFO("check failure: " << static_cast<int>(check.failure) << " " << check.message);
        REQUIRE(check.failure == UpdateChecker::Failure::None);
        REQUIRE(check.verified.has_value());
        const auto& verified = *check.verified;
        CHECK(verified.release.tag == "v0.2.0");
        CHECK(verified.asset.filename == kAssetName);
        CHECK(verified.asset.url == mock.base_url);
        CHECK(verified.manifest.version == "0.2.0");
        CHECK(verified.manifest.asset.sha256_hex == Sha256Hex(ReadBytes(mock.archive_path)));

        auto fixture = PrepareFixture(temp.path / "workspace", v1_exe, helper_exe);
        fs::copy_file(mock.archive_path, fixture.archive,
                      fs::copy_options::overwrite_existing);
        const auto download = UpdateDownload::DownloadVerified(
            verified.asset.url, verified.asset.path, fixture.archive.string(),
            verified.manifest.asset.size, verified.manifest.asset.sha256_hex);
        REQUIRE(download.ok);

        const auto write = [](const fs::path& path, const std::vector<u8>& bytes) {
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(bytes.data()),
                      static_cast<std::streamsize>(bytes.size()));
            return out.good();
        };
        REQUIRE(write(fixture.staging / "manifest.json", verified.manifest_bytes));
        REQUIRE(write(fixture.staging / "manifest.json.sig", verified.manifest_signature));
        REQUIRE(write(fixture.staging / "trust-store.json", verified.trust_store_bytes));
        REQUIRE(write(fixture.staging / "trust-store.json.sig", verified.trust_store_signature));

        const std::string txn = "app-integration-" + label;
        SetEnvironmentVariableA("ZENCHII_APP_TEST_STARTUP_FAIL",
                                startup_failure ? "1" : nullptr);
        const int rc = RunUpdater(updater, fixture.staging, fixture.install, fixture.helper,
                                  fixture.archive, txn);
        SetEnvironmentVariableA("ZENCHII_APP_TEST_STARTUP_FAIL", nullptr);
        const auto log = ReadString(fixture.install / ".zenchii-updater" / "updater.log");
        INFO("updater log: " << log);

        if (startup_failure) {
            CHECK(rc != 0);
            CHECK(Sha256Hex(ReadBytes(fixture.install / "Zenchii.exe")) ==
                  Sha256Hex(ReadBytes(v1_exe)));
            CHECK(ReadString(fixture.install / "qt.conf") == "V1-QT");
            CHECK(log.find("Health check failed; rolling back") != std::string::npos);
            CHECK(log.find("Rollback after health failure: Rollback completed") != std::string::npos);
            CHECK(log.find("Rollback after health failure: Rollback failed") == std::string::npos);
            const auto journal =
                UpdateInstaller::LoadJournal(UpdateInstallState::JournalPath(fixture.install));
            REQUIRE(journal.has_value());
            CHECK(journal->state == "RolledBack");
            std::error_code backup_ec;
            CHECK(!fs::exists(fs::path(journal->backup_dir), backup_ec));
        } else {
            CHECK(rc == 0);
            CHECK(Sha256Hex(ReadBytes(fixture.install / "Zenchii.exe")) ==
                  Sha256Hex(ReadBytes(v2_exe)));
            CHECK(ReadString(fixture.install / "qt.conf") == "V2-QT");
            CHECK(log.find("committed") != std::string::npos);
        }
        CHECK(Inventory(fixture.install / "user") == fixture.user_before);
        CHECK(Inventory(fixture.appdata).size() >= 6);

        WriteString(reports / ("app-integration-" + label + ".txt"),
                    "scenario=" + label + "\ncheck=fail-open test trust\n"
                    "release=v0.2.0\nupdater_exit=" + std::to_string(rc) +
                    "\nupdater_log:\n" + log);
    }
}
