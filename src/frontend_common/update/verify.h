// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "frontend_common/update/manifest.h"

namespace UpdateVerify {

struct FileDigest {
    std::string relative_path;
    std::string sha256_hex;
    u64 size{};
};

struct VerifiedPayload {
    UpdateManifest::UpdateManifest manifest;
    std::filesystem::path archive_path;
    std::vector<FileDigest> staged_files;
};

[[nodiscard]] std::optional<std::string> Sha256File(const std::filesystem::path& path);
[[nodiscard]] bool VerifyArchiveHash(const std::filesystem::path& path, std::string_view expected_hex, u64 expected_size);
[[nodiscard]] std::optional<UpdateManifest::UpdateManifest> VerifyManifestBytes(
    std::span<const u8> manifest_bytes, std::span<const u8> signature_bytes,
    const UpdateManifest::TrustStore& trust_store, UpdateManifest::VerifyError& error);

// Verifies trust store bytes against an embedded/root public key. Fails closed if root missing.
[[nodiscard]] std::optional<UpdateManifest::TrustStore> VerifyTrustStoreBytes(
    std::span<const u8> trust_store_bytes, std::span<const u8> signature_bytes,
    const UpdateCrypto::PublicKey& root_public_key, UpdateManifest::VerifyError& error);

// Returns true when candidate_version is greater than cached_version (anti-replay).
[[nodiscard]] bool IsTrustStoreVersionAccepted(u64 candidate_version, u64 cached_version);

} // namespace UpdateVerify
