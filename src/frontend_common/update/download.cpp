// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "download.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

#include <openssl/evp.h>

#include "common/httplib.h"
#include "common/logging.h"
#include "common/net/ca_store.h"

namespace UpdateDownload {

namespace {

namespace fs = std::filesystem;

std::string ToLowerHex(const std::array<u8, 32>& digest) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(digest.size() * 2);
    for (const u8 byte : digest) {
        out.push_back(digits[byte >> 4]);
        out.push_back(digits[byte & 0x0f]);
    }
    return out;
}

} // namespace

Result DownloadVerified(const std::string& url, const std::string& path,
                        const std::string& destination, u64 expected_size,
                        std::string_view expected_sha256_hex, ProgressCallback progress) {
    if (url.empty() || destination.empty() || expected_sha256_hex.size() != 64) {
        return {.error = "Invalid download parameters"};
    }

    constexpr std::size_t timeout_seconds = 15;
    constexpr int attempts = 3;
    const fs::path final_path{destination};
    const fs::path temp_path{destination + std::string(".download")};

    std::error_code ec;
    fs::remove(temp_path, ec);

    httplib::Client client{url};
    client.set_connection_timeout(timeout_seconds);
    client.set_read_timeout(timeout_seconds);
    client.set_write_timeout(timeout_seconds);
    client.set_follow_location(true);
    Common::Net::ConfigureCaStore(client);

    for (int attempt = 1; attempt <= attempts; ++attempt) {
        if (attempt > 1) {
            std::this_thread::sleep_for(std::chrono::seconds(attempt - 1));
        }

        bool canceled = false;
        EVP_MD_CTX* md = EVP_MD_CTX_new();
        if (md == nullptr || EVP_DigestInit_ex(md, EVP_sha256(), nullptr) != 1) {
            if (md != nullptr) EVP_MD_CTX_free(md);
            fs::remove(temp_path, ec);
            return {.error = "Could not initialize SHA-256"};
        }

        std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            EVP_MD_CTX_free(md);
            return {.error = "Could not open download destination"};
        }

        u64 received = 0;
        auto receiver = [&](const char* data, std::size_t length) -> bool {
            if (length == 0) return true;
            if (received > expected_size || length > expected_size - received) {
                return false;
            }
            if (EVP_DigestUpdate(md, data, length) != 1) {
                return false;
            }
            out.write(data, static_cast<std::streamsize>(length));
            if (!out.good()) return false;
            received += length;
            return true;
        };
        auto on_progress = [&](std::size_t processed, std::size_t total) -> bool {
            if (!progress) return true;
            return progress(processed, total);
        };

        httplib::Result result = client.Get(path, receiver, on_progress);
        out.close();
        if (!result) {
            canceled = result.error() == httplib::Error::Canceled;
            EVP_MD_CTX_free(md);
            fs::remove(temp_path, ec);
            if (canceled || attempt == attempts) {
                return {.error = canceled ? "Download canceled"
                                          : std::string("Download failed: ") +
                                                httplib::to_string(result.error())};
            }
            LOG_WARNING(Frontend, "GET {}{} failed ({}), retrying", url, path,
                        httplib::to_string(result.error()));
            continue;
        }

        const bool transient = result->status >= 500 || result->status == 429;
        if (transient && attempt < attempts) {
            EVP_MD_CTX_free(md);
            fs::remove(temp_path, ec);
            LOG_WARNING(Frontend, "GET {}{} returned {}, retrying", url, path, result->status);
            continue;
        }
        if (result->status >= 400) {
            EVP_MD_CTX_free(md);
            fs::remove(temp_path, ec);
            return {.error = "Download HTTP error " + std::to_string(result->status)};
        }
        if (!result->has_header("content-type")) {
            EVP_MD_CTX_free(md);
            fs::remove(temp_path, ec);
            return {.error = "Download response had no content type"};
        }

        std::array<u8, 32> digest{};
        unsigned int digest_length = 0;
        const bool hash_ok = EVP_DigestFinal_ex(md, digest.data(), &digest_length) == 1 &&
                             digest_length == digest.size();
        EVP_MD_CTX_free(md);
        if (!hash_ok) {
            fs::remove(temp_path, ec);
            return {.error = "Could not finalize SHA-256"};
        }

        std::string actual_hash = ToLowerHex(digest);
        std::string expected(expected_sha256_hex);
        std::transform(expected.begin(), expected.end(), expected.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (received != expected_size || actual_hash != expected) {
            LOG_ERROR(Frontend, "Downloaded asset does not match signed size/SHA-256");
            fs::remove(temp_path, ec);
            return {.error = "Downloaded asset failed signed size/SHA-256 verification"};
        }

        fs::remove(final_path, ec);
        fs::rename(temp_path, final_path, ec);
        if (ec) {
            fs::remove(temp_path, ec);
            return {.error = "Could not commit download: " + ec.message()};
        }
        return {.ok = true};
    }

    return {.error = "Download failed"};
}

} // namespace UpdateDownload
