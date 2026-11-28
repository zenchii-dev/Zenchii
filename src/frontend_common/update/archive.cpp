// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend_common/update/archive.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <memory>
#include <unordered_map>

#include "common/logging.h"
#include "frontend_common/update/manifest.h"
#include "frontend_common/update/verify.h"

#include "frontend_common/update/minizip/ioapi.h"
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "frontend_common/update/minizip/iowin32.h"
#endif
#include "frontend_common/update/minizip/unzip.h"

namespace fs = std::filesystem;

namespace UpdateArchive {

namespace {

bool IsSafeRelative(const std::string& name) {
    return UpdateManifest::IsSafeRelativeManifestPath(name);
}

std::string NormalizeZipName(std::string name) {
    for (auto& c : name) if (c == '\\') c = '/';
    while (name.starts_with("./")) name = name.substr(2);
    while (!name.empty() && name.front() == '/') name.erase(name.begin());
    return name;
}

bool IsContained(const fs::path& base, const fs::path& candidate) {
    std::error_code ec;
    auto b = fs::weakly_canonical(base, ec);
    if (ec) return false;
    auto c = fs::weakly_canonical(candidate, ec);
    if (ec) return false;
    auto bs = b.generic_string();
    auto cs = c.generic_string();
    if (!bs.empty() && bs.back() == '/') bs.pop_back();
    return cs == bs || (cs.starts_with(bs) && cs.size() > bs.size() && cs[bs.size()] == '/');
}

bool HasUnsafeAdsOrDeviceName(const std::string& name) {
    // Reject NTFS ADS ":" in any component and device names like CON/NUL etc on Windows.
    if (name.find(':') != std::string::npos) return true;
#ifdef _WIN32
    size_t start = 0;
    while (start <= name.size()) {
        size_t end = name.find_first_of("/\\", start);
        std::string part = name.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!part.empty()) {
            while (!part.empty() && (part.back() == '.' || part.back() == ' ')) part.pop_back();
            auto dot = part.find('.');
            auto base = part.substr(0, dot);
            for (auto& c : base) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            static const char* kDevices[] = {"CON","PRN","AUX","NUL","COM1","COM2","COM3","COM4","COM5","COM6","COM7","COM8","COM9",
                                             "LPT1","LPT2","LPT3","LPT4","LPT5","LPT6","LPT7","LPT8","LPT9"};
            for (auto* d : kDevices) if (base == d) return true;
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
#endif
    return false;
}

#ifdef _WIN32
bool HasReparsePoint(const fs::path& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return false;
    return (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

bool PathOrParentHasReparsePoint(const fs::path& base, fs::path rel) {
    fs::path cur = base;
    if (HasReparsePoint(cur)) return true;
    for (const auto& part : rel) {
        cur /= part;
        std::error_code ec;
        if (fs::exists(cur, ec) && HasReparsePoint(cur)) return true;
    }
    return false;
}
#endif

} // namespace

ExtractResult ExtractZipSecure(const fs::path& zip_path, const fs::path& staging_dir,
                               const std::vector<UpdateManifest::ManifestFile>& expected_files,
                               Progress progress) {
    ExtractResult r;
    std::error_code ec;
    if (!fs::exists(zip_path, ec) || !fs::is_regular_file(zip_path, ec)) {
        r.error = "Archive does not exist";
        return r;
    }
    fs::create_directories(staging_dir, ec);
    if (ec) { r.error = "Cannot create staging directory"; return r; }

    std::unordered_map<std::string, UpdateManifest::ManifestFile> expected;
    expected.reserve(expected_files.size());
    for (const auto& f : expected_files) {
        if (!IsSafeRelative(f.path) || !UpdateCrypto::ParseSha256Hex(f.sha256_hex)) {
            r.error = "Invalid manifest file inventory";
            return r;
        }
        expected[f.path] = f;
    }

#ifdef _WIN32
    zlib_filefunc64_def ffunc{};
    fill_win32_filefunc64W(&ffunc);
    unzFile uf = unzOpen2_64(zip_path.c_str(), &ffunc);
#else
    unzFile uf = unzOpen64(zip_path.string().c_str());
#endif
    if (!uf) { r.error = "Cannot open archive"; return r; }

    auto close_uf = std::unique_ptr<void, decltype(&unzClose)>(uf, &unzClose);

    unz_global_info64 gi{};
    if (unzGetGlobalInfo64(uf, &gi) != UNZ_OK) {
        r.error = "Cannot read archive metadata";
        return r;
    }

    std::size_t done = 0;
    const std::size_t total = static_cast<std::size_t>(gi.number_entry);
    std::unordered_map<std::string, bool> seen;

    int rc = unzGoToFirstFile(uf);
    while (rc == UNZ_OK) {
        char namebuf[1024]{};
        unz_file_info64 fi{};
        if (unzGetCurrentFileInfo64(uf, &fi, namebuf, sizeof(namebuf), nullptr, 0, nullptr, 0) != UNZ_OK) {
            r.error = "Cannot read archive entry metadata";
            return r;
        }
        std::string raw_name(namebuf, fi.size_filename);
        std::string name = NormalizeZipName(raw_name);
        const bool is_dir = !name.empty() && (raw_name.back() == '/' || raw_name.back() == '\\');

        // Reject unsafe paths/ADS/absolute/traversal/symlink attributes.
        if (name.empty() || !IsSafeRelative(name) || HasUnsafeAdsOrDeviceName(raw_name) || HasUnsafeAdsOrDeviceName(name)) {
            r.error = "Unsafe archive entry path: " + raw_name;
            return r;
        }

        // Detect symlinks in external attributes (Unix mode in high 16 bits)
        const u32 made_by = (fi.version >> 8) & 0xFF;
        const u32 ext = static_cast<u32>(fi.external_fa >> 16);
        const bool is_symlink = (made_by == 3 /*Unix*/ || made_by == 19 /*OSX*/) && ((ext & 0170000) == 0120000);
        if (is_symlink) {
            r.error = "Archive contains symlink: " + name;
            return r;
        }
        // Windows reparse/junction marker not standard in zip, but reject suspicious attrs.
#ifdef _WIN32
        const DWORD win_attrs = static_cast<DWORD>(fi.external_fa & 0xFFFF);
        if (win_attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
            r.error = "Archive contains reparse point: " + name;
            return r;
        }
#endif

        const auto it = expected.find(name);
        if (!is_dir && it == expected.end()) {
            r.error = "Unexpected archive entry: " + name;
            return r;
        }
        if (it != expected.end() && is_dir) {
            r.error = "Archive entry type mismatch: " + name;
            return r;
        }
        if (seen.contains(name)) {
            r.error = "Duplicate archive entry: " + name;
            return r;
        }

        const fs::path out_path = staging_dir / fs::path(name);
        if (!IsContained(staging_dir, out_path.parent_path())) {
            r.error = "Archive containment violation: " + name;
            return r;
        }

#ifdef _WIN32
        if (PathOrParentHasReparsePoint(staging_dir, fs::path(name).parent_path())) {
            r.error = "Reparse point in extraction path: " + name;
            return r;
        }
#endif

        if (is_dir) {
            fs::create_directories(out_path, ec);
            if (ec) { r.error = "Cannot create directory: " + name; return r; }
        } else {
            const auto& mf = it->second;
            if (fi.uncompressed_size != mf.size) {
                r.error = "Archive entry size mismatch: " + name;
                return r;
            }
            fs::create_directories(out_path.parent_path(), ec);
            if (ec) { r.error = "Cannot create parent directory: " + name; return r; }

#ifdef _WIN32
            if (PathOrParentHasReparsePoint(staging_dir, fs::path(name).parent_path())) {
                r.error = "Reparse point in extraction path: " + name;
                return r;
            }
#endif

            if (unzOpenCurrentFile(uf) != UNZ_OK) {
                r.error = "Cannot open archive entry: " + name;
                return r;
            }

            fs::path tmp_path = out_path;
            tmp_path += ".tmp";
            {
                std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
                if (!out) { unzCloseCurrentFile(uf); r.error = "Cannot write extracted file: " + name; return r; }
                std::vector<char> buf(1024 * 1024);
                u64 written = 0;
                int nread = 0;
                do {
                    nread = unzReadCurrentFile(uf, buf.data(), static_cast<unsigned int>(buf.size()));
                    if (nread < 0) {
                        out.close(); fs::remove(tmp_path, ec);
                        unzCloseCurrentFile(uf);
                        r.error = "Cannot read archive entry: " + name;
                        return r;
                    }
                    if (nread > 0) {
                        out.write(buf.data(), nread);
                        written += static_cast<u64>(nread);
                        if (!out.good() || written > mf.size) {
                            out.close(); fs::remove(tmp_path, ec);
                            unzCloseCurrentFile(uf);
                            r.error = "Extracted file write/size error: " + name;
                            return r;
                        }
                    }
                } while (nread > 0);
                out.flush();
                if (!out.good() || written != mf.size) {
                    out.close(); fs::remove(tmp_path, ec);
                    unzCloseCurrentFile(uf);
                    r.error = "Extracted file size mismatch: " + name;
                    return r;
                }
            }
            unzCloseCurrentFile(uf);

#ifdef _WIN32
            if (HasReparsePoint(tmp_path)) {
                fs::remove(tmp_path, ec);
                r.error = "Extracted file became reparse point: " + name;
                return r;
            }
#endif

            const auto actual = UpdateVerify::Sha256File(tmp_path);
            if (!actual || *actual != mf.sha256_hex) {
                fs::remove(tmp_path, ec);
                r.error = "Extracted file hash mismatch: " + name;
                return r;
            }

            fs::rename(tmp_path, out_path, ec);
            if (ec) {
                fs::remove(tmp_path, ec);
                r.error = "Cannot finalize extracted file: " + name;
                return r;
            }
            seen[name] = true;
            r.extracted_paths.push_back(name);
        }

        ++done;
        if (progress) progress(done, total);
        rc = unzGoToNextFile(uf);
    }

    if (rc != UNZ_END_OF_LIST_OF_FILE) {
        r.error = "Archive iteration failed";
        return r;
    }

    for (const auto& [path, mf] : expected) {
        if (!seen.contains(path)) {
            r.error = "Missing required file from archive: " + path;
            return r;
        }
    }

    r.ok = true;
    return r;
}

} // namespace UpdateArchive
