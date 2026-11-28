// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Test-only stand-in for Zenchii.exe's post-update health acknowledgement protocol. It is never
// packaged or built into production targets. The updater launches it with the same arguments it
// passes to the real application: --update-health-txn <id> --update-health-ver <version>.

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>

#include <windows.h>

#include <shellapi.h>

#include <nlohmann/json.hpp>

#include "frontend_common/update/install_state.h"

namespace fs = std::filesystem;

namespace {

std::wstring GetArgValue(int argc, LPWSTR* argv, const wchar_t* name) {
    for (int i = 1; i + 1 < argc; ++i) {
        if (wcscmp(argv[i], name) == 0) return argv[i + 1];
    }
    return {};
}

std::string Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (length <= 0) return {};
    std::string s(static_cast<size_t>(length - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), length, nullptr, nullptr);
    return s;
}

bool Flush(const fs::path& path) {
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    const BOOL ok = FlushFileBuffers(handle);
    CloseHandle(handle);
    return ok == TRUE;
}

} // namespace

int main() {
    // Forced startup failure: exit before acknowledging, like a broken updated application.
    if (const char* fail = std::getenv("ZENCHII_APP_TEST_STARTUP_FAIL");
        fail != nullptr && *fail == '1') {
        return 1;
    }

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv == nullptr) return 2;
    const auto txn = Narrow(GetArgValue(argc, argv, L"--update-health-txn"));
    const auto version = Narrow(GetArgValue(argc, argv, L"--update-health-ver"));
    LocalFree(argv);
    if (txn.empty() || version.empty()) return 2;

    std::array<wchar_t, MAX_PATH> module_path{};
    const DWORD length = GetModuleFileNameW(nullptr, module_path.data(),
                                            static_cast<DWORD>(module_path.size()));
    if (length == 0 || length >= module_path.size()) return 2;
    const fs::path install_dir = fs::path(std::wstring(module_path.data(), length)).parent_path();

    nlohmann::json ack;
    ack["schema_version"] = 1;
    ack["transaction_id"] = txn;
    ack["version"] = version;
    ack["ack_at_unix"] = static_cast<std::uint64_t>(std::time(nullptr));

    const fs::path final_path = UpdateInstallState::HealthAckPath(install_dir);
    const fs::path temp_path = fs::path(final_path).concat(".tmp");
    std::error_code ec;
    fs::create_directories(final_path.parent_path(), ec);
    if (ec) return 3;

    const auto text = ack.dump(2);
    {
        std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
        if (!out) return 3;
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out.good()) return 3;
    }
    if (!Flush(temp_path)) {
        fs::remove(temp_path, ec);
        return 3;
    }
    fs::rename(temp_path, final_path, ec);
    if (ec) {
        fs::remove(temp_path, ec);
        return 3;
    }
    return 0;
}
