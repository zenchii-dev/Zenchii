// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Installs a staged update for Windows. Zenchii copies this program to a temporary folder and starts
// it before closing, because the running Zenchii.exe and its DLLs cannot be replaced.
//
// zenchii-updater.exe <process id> <staging folder> <install folder> <program to start>
//   [--txn <id>] [--target <version>] [--previous <version>] [--channel <name>]
//   [--asset <name>] [--asset-size <n>] [--asset-sha256 <hex>] [--manifest-sha256 <hex>]
//   [--archive <path>]
// Security: updater independently verifies signed manifest, trust store, archive and per-file inventory.
// It does NOT trust verification flags from Zenchii.exe.

#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <system_error>
#include <vector>

#include <windows.h>

#include <shellapi.h>

#include "frontend_common/update/archive.h"
#include "frontend_common/update/install_state.h"
#include "frontend_common/update/journal.h"
#include "frontend_common/update/manifest.h"
#include "frontend_common/update/trust_config.h"
#include "frontend_common/update/verify.h"
#include "frontend_common/update_installer.h"

namespace fs = std::filesystem;

namespace {

void Log(const fs::path& install_dir, const std::string& message) {
    std::error_code ec;
    fs::create_directories(UpdateInstallState::StateDir(install_dir), ec);
    std::ofstream{UpdateInstallState::StateDir(install_dir) / "updater.log", std::ios::app}
        << message << '\n';
}

// zenchii-updater-test is a headless harness. Suppress only the modal presentation; every
// decision, log line, and exit code below remains identical to the production updater.
void ShowUpdaterMessage(const wchar_t* text, const wchar_t* caption, UINT type) {
#if defined(ZENCHII_UPDATER_TEST_NO_UI)
    (void)text;
    (void)caption;
    (void)type;
#else
    MessageBoxW(nullptr, text, caption, type);
#endif
}

std::wstring GetArgValue(int argc, LPWSTR* argv, const wchar_t* name) {
    for (int i = 5; i + 1 < argc; ++i) {
        if (wcscmp(argv[i], name) == 0) return argv[i + 1];
    }
    return {};
}

std::string Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string s(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), len, nullptr, nullptr);
    return s;
}

void StartProgram(const fs::path& program, const fs::path& install_dir) {
    std::wstring command = L"\"" + program.wstring() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        install_dir.c_str(), &startup, &info)) {
        Log(install_dir, "Could not start the program after the update");
        return;
    }
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
}

} // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 5) {
        return 2;
    }
    const DWORD pid = static_cast<DWORD>(std::wcstoul(argv[1], nullptr, 10));
    fs::path staging{argv[2]};
    const fs::path install_dir{argv[3]};
    const fs::path program{argv[4]};

    UpdateInstaller::InstallOptions opts;
    opts.transaction_id = Narrow(GetArgValue(argc, argv, L"--txn"));
    opts.target_version = Narrow(GetArgValue(argc, argv, L"--target"));
    opts.previous_version = Narrow(GetArgValue(argc, argv, L"--previous"));
    opts.channel = Narrow(GetArgValue(argc, argv, L"--channel"));
    opts.asset_name = Narrow(GetArgValue(argc, argv, L"--asset"));
    {
        const auto sz = Narrow(GetArgValue(argc, argv, L"--asset-size"));
        if (!sz.empty()) opts.asset_size = std::strtoull(sz.c_str(), nullptr, 10);
    }
    opts.asset_sha256 = Narrow(GetArgValue(argc, argv, L"--asset-sha256"));
    opts.manifest_sha256 = Narrow(GetArgValue(argc, argv, L"--manifest-sha256"));
    const fs::path archive_path = [&] {
        auto a = GetArgValue(argc, argv, L"--archive");
        return a.empty() ? fs::path{} : fs::path(a);
    }();
    const bool rollback_mode = [&] {
        for (int i = 1; i < argc; ++i) if (wcscmp(argv[i], L"--rollback") == 0) return true;
        return false;
    }();
    LocalFree(argv);

    // First, recover any incomplete transaction.
    auto recovery = UpdateInstaller::RecoverPending(install_dir);
    Log(install_dir, std::string("Recovery: ") + recovery.message);

    if (rollback_mode) {
        // Manual rollback: restore backup through same machinery.
        auto rb = UpdateInstaller::RollbackToBackup(install_dir);
        Log(install_dir, std::string("Manual rollback: ") + rb.message);
        if (!rb.success) {
            ShowUpdaterMessage(L"Zenchii could not restore the previous version. Your installation was not changed.",
                               L"Zenchii update", MB_OK | MB_ICONERROR);
        }
        StartProgram(program, install_dir);
        return rb.success ? 0 : 1;
    }

    if (HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid)) {
        const DWORD wait = WaitForSingleObject(process, 120000);
        CloseHandle(process);
        if (wait != WAIT_OBJECT_0) {
            Log(install_dir, "Zenchii did not close in time, the update was not installed");
            ShowUpdaterMessage(
                L"Zenchii did not close in time, so the update was not installed. Your "
                L"installation was not changed. Try the update again.",
                L"Zenchii update", MB_OK | MB_ICONINFORMATION);
            StartProgram(program, install_dir);
            return 1;
        }
    }

    std::error_code ec;
    auto read_file = [](const fs::path& p) -> std::optional<std::vector<u8>> {
        std::ifstream in(p, std::ios::binary);
        if (!in) return std::nullopt;
        return std::vector<u8>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };

    // Independent revalidation in helper: never trust Zenchii.exe verification flags.
    const auto manifest_path = staging / "manifest.json";
    const auto manifest_sig_path = staging / "manifest.json.sig";
    const auto trust_path = staging / "trust-store.json";
    const auto trust_sig_path = staging / "trust-store.json.sig";
    const auto manifest_bytes = read_file(manifest_path);
    const auto manifest_sig = read_file(manifest_sig_path);
    if (!manifest_bytes || !manifest_sig) {
        Log(install_dir, "Missing manifest/signature in staging");
        StartProgram(program, install_dir);
        return 1;
    }
    if (manifest_sig->size() != 64) {
        Log(install_dir, "Invalid manifest signature size");
        StartProgram(program, install_dir);
        return 1;
    }

    UpdateManifest::VerifyError verr{};
    UpdateManifest::TrustStore trust_store{};
    const auto root = UpdateTrust::EmbeddedRootPublicKey();
    if (root) {
        const auto ts_bytes = read_file(trust_path);
        const auto ts_sig = read_file(trust_sig_path);
        if (!ts_bytes || !ts_sig) {
            Log(install_dir, "Missing trust store in staging");
            StartProgram(program, install_dir);
            return 1;
        }
        auto ts = UpdateVerify::VerifyTrustStoreBytes(*ts_bytes, *ts_sig, *root, verr);
        if (!ts) { Log(install_dir, "Trust store verification failed"); StartProgram(program, install_dir); return 1; }
        trust_store = std::move(*ts);
    } else {
#if defined(ZENCHII_TEST_UPDATE_TRUST)
        // Test-only trust injection: staging must provide trust-store signed by a key contained in it.
        // This build flag must never be enabled for production binaries.
        const auto ts_bytes = read_file(trust_path);
        const auto ts_sig = read_file(trust_sig_path);
        if (!ts_bytes || !ts_sig || ts_sig->size() != UpdateCrypto::Ed25519SignatureSize) {
            Log(install_dir, "Updater refused: missing/invalid test trust store");
            StartProgram(program, install_dir);
            return 1;
        }
        auto ts = UpdateManifest::ParseTrustStore(
            std::string_view(reinterpret_cast<const char*>(ts_bytes->data()), ts_bytes->size()), verr);
        if (!ts) { Log(install_dir, "Invalid test trust store"); StartProgram(program, install_dir); return 1; }
        std::array<u8, UpdateCrypto::Ed25519SignatureSize> sig{};
        std::copy_n(ts_sig->begin(), sig.size(), sig.begin());
        bool sig_ok = false;
        for (const auto& k : ts->keys) {
            if (k.revoked) continue;
            if (UpdateCrypto::VerifyEd25519(k.public_key, std::span<const u8>(ts_bytes->data(), ts_bytes->size()), sig)) {
                sig_ok = true; break;
            }
        }
        if (!sig_ok) { Log(install_dir, "Test trust store signature invalid"); StartProgram(program, install_dir); return 1; }
        trust_store = std::move(*ts);
#else
        Log(install_dir, "Updater refused: production trust not provisioned");
        StartProgram(program, install_dir);
        return 1;
#endif
    }

    auto manifest = UpdateVerify::VerifyManifestBytes(*manifest_bytes, *manifest_sig, trust_store, verr);
    if (!manifest) { Log(install_dir, "Manifest verification failed"); StartProgram(program, install_dir); return 1; }
    if (!UpdateManifest::ValidateManifestFileInventory(*manifest, verr)) {
        Log(install_dir, "Manifest file inventory invalid"); StartProgram(program, install_dir); return 1;
    }

    // Bind manifest to expected staged archive if provided.
    if (!archive_path.empty()) {
        std::error_code aec;
        const auto asz = fs::file_size(archive_path, aec);
        if (aec || asz != manifest->asset.size) {
            Log(install_dir, "Archive size mismatch"); StartProgram(program, install_dir); return 1;
        }
        const auto ah = UpdateVerify::Sha256File(archive_path);
        if (!ah || *ah != manifest->asset.sha256_hex) {
            Log(install_dir, "Archive hash mismatch"); StartProgram(program, install_dir); return 1;
        }
        // Secure extraction into staging/payload
        const auto payload_dir = staging / "payload";
        fs::remove_all(payload_dir, ec);
        fs::create_directories(payload_dir, ec);
        auto ex = UpdateArchive::ExtractZipSecure(archive_path, payload_dir, manifest->files);
        if (!ex.ok) {
            Log(install_dir, "Secure extraction failed: " + ex.error);
            StartProgram(program, install_dir);
            return 1;
        }
        // Install from payload directory
        staging = payload_dir;
    }

    // Populate options from manifest (authoritative), not caller flags.
    opts.target_version = manifest->version;
    opts.channel = manifest->channel;
    opts.asset_name = manifest->asset.name;
    opts.asset_size = manifest->asset.size;
    opts.asset_sha256 = manifest->asset.sha256_hex;
    opts.manifest_sha256 = UpdateVerify::Sha256File(manifest_path).value_or("");
    opts.expected_file_hashes.clear();
    opts.expected_file_sizes.clear();
    for (const auto& f : manifest->files) {
        opts.expected_file_hashes.emplace_back(f.path, f.sha256_hex);
        opts.expected_file_sizes.emplace_back(f.path, f.size);
    }
    opts.allow_unexpected_files = false;
    opts.require_expected_hashes = true;

    auto result = UpdateInstaller::InstallTransactional(staging, install_dir, opts);
    if (result.success) {
        Log(install_dir, "Installed staged update: " + result.message);
        // Launch new app and wait briefly for health ack; if not acked, rollback.
        std::wstring command = L"\"" + program.wstring() + L"\" --update-health-txn " +
                               std::wstring(opts.transaction_id.begin(), opts.transaction_id.end()) +
                               L" --update-health-ver " +
                               std::wstring(opts.target_version.begin(), opts.target_version.end());
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION info{};
        if (CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                           install_dir.c_str(), &startup, &info)) {
            CloseHandle(info.hThread);
            // Wait up to 90s for health ack file.
            bool healthy = false;
            for (int i = 0; i < 90; ++i) {
                WaitForSingleObject(info.hProcess, 1000);
                const auto ack = UpdateInstaller::ReadHealthAckVersion(install_dir, opts.transaction_id);
                if (ack && *ack == opts.target_version) {
                    healthy = true;
                    break;
                }
                DWORD exit_code = STILL_ACTIVE;
                if (GetExitCodeProcess(info.hProcess, &exit_code) && exit_code != STILL_ACTIVE) {
                    // process exited; check ack once more
                    const auto ack2 = UpdateInstaller::ReadHealthAckVersion(install_dir, opts.transaction_id);
                    healthy = ack2 && *ack2 == opts.target_version;
                    break;
                }
            }
            CloseHandle(info.hProcess);
            if (healthy) {
                // Commit: remove staging but preserve backup as last known-good rollback point.
                auto jp = UpdateInstallState::JournalPath(install_dir);
                bool committed = false;
                if (auto jopt = UpdateInstaller::LoadJournal(jp)) {
                    auto j = *jopt;
                    fs::remove_all(fs::path(j.staging_dir), ec);
                    j.state = "Committed";
                    j.updated_at_unix = static_cast<u64>(std::time(nullptr));
                    committed = UpdateInstaller::SaveJournal(jp, j);
                }
                if (!committed) {
                    Log(install_dir, "Update health check passed but the journal could not be committed; recovery will retry on next launch");
                    ShowUpdaterMessage(
                        L"Zenchii started successfully, but the update could not be marked complete. It will be finalized the next time Zenchii starts.",
                        L"Zenchii update", MB_OK | MB_ICONWARNING);
                    StartProgram(program, install_dir);
                    return 1;
                }
                Log(install_dir, "Update health check passed; committed (backup retained as last known-good)");
                return 0;
            }

            Log(install_dir, "Health check failed; rolling back");
            auto rb = UpdateInstaller::RecoverPending(install_dir); // will rollback because no ack
            Log(install_dir, std::string("Rollback after health failure: ") + rb.message);
            if (!rb.success) {
                ShowUpdaterMessage(
                    L"The updated Zenchii did not start correctly and automatic rollback failed. Your installation may require recovery.",
                    L"Zenchii update", MB_OK | MB_ICONERROR);
            } else {
                ShowUpdaterMessage(
                    L"The updated Zenchii did not start correctly. The previous version was restored.",
                    L"Zenchii update", MB_OK | MB_ICONERROR);
            }
            StartProgram(program, install_dir);
            return 1;
        }
        Log(install_dir, "Could not start updated program; rolling back");
        UpdateInstaller::RecoverPending(install_dir);
        StartProgram(program, install_dir);
        return 1;
    }

    Log(install_dir, "Install failed: " + result.message);
    ShowUpdaterMessage(
        L"Zenchii could not install the update. Your previous version was kept. "
        L"See .zenchii-updater\\updater.log for details.",
        L"Zenchii update", MB_OK | MB_ICONERROR);
    StartProgram(program, install_dir);
    return 1;
}
