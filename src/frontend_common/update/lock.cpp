#include "frontend_common/update/lock.h"
#include "frontend_common/update/install_state.h"
#include <system_error>
#include <mutex>
#include <unordered_map>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace UpdateInstaller {

namespace {
std::mutex g_lock_mu;
std::unordered_map<std::string, int> g_lock_counts;
#ifdef _WIN32
std::unordered_map<std::string, HANDLE> g_lock_handles;
#endif
}

UpdateLock AcquireUpdateLock(const fs::path& install_dir, std::string* error) {
    UpdateLock l;
    std::error_code ec;
    const auto dir = UpdateInstallState::StateDir(install_dir);
    fs::create_directories(dir, ec);
    l.path = dir / "transaction.lock";
    const auto key = l.path.generic_string();

    std::scoped_lock lk(g_lock_mu);
    auto& count = g_lock_counts[key];
    if (count > 0) {
        ++count;
        l.locked = true;
        l.owns_file_lock = false;
        return l;
    }

#ifdef _WIN32
    HANDLE h = CreateFileW(l.path.c_str(), GENERIC_READ | GENERIC_WRITE,
                           0 /* exclusive */, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (error) *error = "Cannot acquire update transaction lock";
        return l;
    }
    g_lock_handles[key] = h;
    l.owns_file_lock = true;
#else
    (void)error;
#endif
    count = 1;
    l.locked = true;
    return l;
}

void ReleaseUpdateLock(UpdateLock& lock) {
    if (!lock.locked) return;
    const auto key = lock.path.generic_string();
    std::scoped_lock lk(g_lock_mu);
    auto it = g_lock_counts.find(key);
    if (it == g_lock_counts.end() || it->second <= 0) {
        lock.locked = false;
        return;
    }
    --it->second;
    if (it->second == 0) {
#ifdef _WIN32
        auto hit = g_lock_handles.find(key);
        if (hit != g_lock_handles.end()) {
            CloseHandle(hit->second);
            g_lock_handles.erase(hit);
        }
#endif
        g_lock_counts.erase(it);
    }
    lock.locked = false;
    lock.owns_file_lock = false;
}

} // namespace UpdateInstaller
