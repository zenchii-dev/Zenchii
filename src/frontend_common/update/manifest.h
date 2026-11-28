// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"
#include "frontend_common/update/crypto.h"

namespace UpdateManifest {

constexpr int ManifestSchemaVersion = 1;
constexpr std::string_view ProductId = "zenchii";
// Release ZIPs include the Qt theme tree, so the signed file inventory is larger than 64 KiB.
constexpr size_t MaxManifestBytes = 512 * 1024;
constexpr size_t MaxTrustStoreBytes = 64 * 1024;

struct ManifestAsset {
    std::string name;
    u64 size{};
    std::string sha256_hex;
};

struct ManifestFile {
    std::string path; // validated relative path, forward slashes
    u64 size{};
    std::string sha256_hex;
};

struct UpdateManifest {
    int schema_version{};
    std::string product;
    std::string version;
    std::string tag;
    std::string channel;
    std::string platform;
    std::string min_updater_version;
    std::string key_id;
    ManifestAsset asset;
    std::vector<ManifestFile> files; // signed per-file inventory; required for install
};

struct TrustKey {
    std::string key_id;
    UpdateCrypto::PublicKey public_key{};
    bool revoked{};
    std::string expires_at; // RFC3339, optional
};

struct TrustStore {
    int schema_version{};
    std::string product;
    std::vector<TrustKey> keys;
    u64 version{}; // monotonic anti-replay
};

enum class VerifyError {
    None,
    InvalidFormat,
    SchemaMismatch,
    ProductMismatch,
    PlatformMismatch,
    VersionMismatch,
    TagMismatch,
    ChannelMismatch,
    AssetMismatch,
    SizeMismatch,
    HashMismatch,
    SignatureInvalid,
    UnknownKey,
    RevokedKey,
    TrustStoreInvalid,
    ReplayDetected,
    NotProvisioned,
};

[[nodiscard]] std::optional<UpdateManifest> ParseManifest(std::string_view json_bytes,
                                                          VerifyError& error);
[[nodiscard]] std::optional<TrustStore> ParseTrustStore(std::string_view json_bytes,
                                                        VerifyError& error);
[[nodiscard]] bool VerifyManifestSignature(std::span<const u8> manifest_bytes,
                                           std::span<const u8, UpdateCrypto::Ed25519SignatureSize> signature,
                                           const TrustStore& trust, std::string_view key_id,
                                           VerifyError& error);
[[nodiscard]] bool IsSafeRelativeManifestPath(std::string_view path);

[[nodiscard]] bool ValidateManifestForRelease(const UpdateManifest& manifest,
                                             std::string_view expected_product,
                                             std::string_view expected_platform,
                                             std::string_view expected_tag,
                                             std::string_view expected_version,
                                             std::string_view expected_channel,
                                             std::string_view expected_asset_name,
                                             u64 expected_asset_size,
                                             std::string_view expected_sha256_hex,
                                             VerifyError& error);

[[nodiscard]] bool ValidateManifestFileInventory(const UpdateManifest& manifest, VerifyError& error);

} // namespace UpdateManifest
