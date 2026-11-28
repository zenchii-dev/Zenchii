#pragma once
#include <filesystem>
#include <string>

namespace UpdateInstaller {

struct UpdateLock {
    std::filesystem::path path;
    bool locked = false;
    bool owns_file_lock = false;
};

// Acquires exclusive lock for update transactions. Reentrant within the same process.
// Returns locked=false on failure.
[[nodiscard]] UpdateLock AcquireUpdateLock(const std::filesystem::path& install_dir, std::string* error = nullptr);
void ReleaseUpdateLock(UpdateLock& lock);

struct ScopedUpdateLock {
    UpdateLock lock;
    explicit ScopedUpdateLock(const std::filesystem::path& install_dir, std::string* error = nullptr)
        : lock(AcquireUpdateLock(install_dir, error)) {}
    ~ScopedUpdateLock() { ReleaseUpdateLock(lock); }
    [[nodiscard]] bool ok() const { return lock.locked; }
};

} // namespace UpdateInstaller
