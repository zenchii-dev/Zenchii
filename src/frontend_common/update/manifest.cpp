// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend_common/update/manifest.h"

#include <algorithm>
#include <array>

#include <nlohmann/json.hpp>

namespace UpdateManifest {

namespace {

bool IsLowerHex64(std::string_view s) {
    return s.size() == 64 && std::ranges::all_of(s, [](unsigned char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}

bool HasOnlyAllowedManifestFields(const nlohmann::json& j) {
    static constexpr std::array allowed = {
        "schema_version", "product", "version", "tag", "channel", "platform",
        "min_updater_version", "key_id", "asset", "files"};
    for (auto it = j.begin(); it != j.end(); ++it) {
        if (std::ranges::find(allowed, it.key()) == allowed.end()) {
            return false;
        }
    }
    return true;
}

bool IsSafeRelativeManifestPathImpl(std::string_view path) {
    if (path.empty() || path.size() > 512) return false;
    if (path.front() == '/' || path.front() == '\\') return false;
    if (path.find(':') != std::string_view::npos) return false;
    if (path.find('\0') != std::string_view::npos) return false;
    // Reject ADS and Windows-invalid control chars
    for (unsigned char c : path) {
        if (c < 0x20 || c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*') return false;
    }
    size_t start = 0;
    while (start < path.size()) {
        size_t end = path.find_first_of("/\\", start);
        const auto part = path.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
        if (part.empty() || part == "." || part == "..") return false;
        // Reject trailing dots/spaces (Windows path normalization)
        if (part.back() == '.' || part.back() == ' ') return false;
        // Reject ADS stream syntax in component
        if (part.find(':') != std::string_view::npos) return false;
        start = end == std::string_view::npos ? path.size() : end + 1;
    }
    return true;
}

} // namespace

std::optional<UpdateManifest> ParseManifest(std::string_view json_bytes, VerifyError& error) {
    error = VerifyError::None;
    if (json_bytes.size() == 0 || json_bytes.size() > MaxManifestBytes) {
        error = VerifyError::InvalidFormat;
        return std::nullopt;
    }
    nlohmann::json j = nlohmann::json::parse(json_bytes, nullptr, false, true);
    if (j.is_discarded() || !j.is_object()) {
        error = VerifyError::InvalidFormat;
        return std::nullopt;
    }
    if (!HasOnlyAllowedManifestFields(j)) {
        error = VerifyError::SchemaMismatch;
        return std::nullopt;
    }
    const auto get_str = [&](const char* k) -> std::optional<std::string> {
        if (!j.contains(k) || !j[k].is_string()) return std::nullopt;
        return j[k].get<std::string>();
    };
    if (!j.contains("schema_version") || !j["schema_version"].is_number_integer()) {
        error = VerifyError::SchemaMismatch;
        return std::nullopt;
    }
    UpdateManifest m;
    m.schema_version = j["schema_version"].get<int>();
    if (m.schema_version != ManifestSchemaVersion) {
        error = VerifyError::SchemaMismatch;
        return std::nullopt;
    }
    auto product = get_str("product");
    auto version = get_str("version");
    auto tag = get_str("tag");
    auto channel = get_str("channel");
    auto platform = get_str("platform");
    auto min_updater = get_str("min_updater_version");
    auto key_id = get_str("key_id");
    if (!product || !version || !tag || !channel || !platform || !min_updater || !key_id) {
        error = VerifyError::InvalidFormat;
        return std::nullopt;
    }
    m.product = *product;
    m.version = *version;
    m.tag = *tag;
    m.channel = *channel;
    m.platform = *platform;
    m.min_updater_version = *min_updater;
    m.key_id = *key_id;
    if (!j.contains("asset") || !j["asset"].is_object()) {
        error = VerifyError::InvalidFormat;
        return std::nullopt;
    }
    const auto& a = j["asset"];
    if (!a.contains("name") || !a["name"].is_string() || !a.contains("size") ||
        !a["size"].is_number_unsigned() || !a.contains("sha256") || !a["sha256"].is_string()) {
        error = VerifyError::InvalidFormat;
        return std::nullopt;
    }
    m.asset.name = a["name"].get<std::string>();
    m.asset.size = a["size"].get<u64>();
    m.asset.sha256_hex = a["sha256"].get<std::string>();
    if (!IsLowerHex64(m.asset.sha256_hex)) {
        error = VerifyError::HashMismatch;
        return std::nullopt;
    }
    if (m.asset.name.empty() || m.key_id.empty()) {
        error = VerifyError::InvalidFormat;
        return std::nullopt;
    }

    // Signed per-file inventory is required for secure install.
    if (!j.contains("files") || !j["files"].is_array() || j["files"].empty()) {
        error = VerifyError::InvalidFormat;
        return std::nullopt;
    }
    for (const auto& f : j["files"]) {
        if (!f.is_object() || !f.contains("path") || !f["path"].is_string() ||
            !f.contains("size") || !f["size"].is_number_unsigned() ||
            !f.contains("sha256") || !f["sha256"].is_string()) {
            error = VerifyError::InvalidFormat;
            return std::nullopt;
        }
        if (f.size() != 3) {
            error = VerifyError::SchemaMismatch;
            return std::nullopt;
        }
        ManifestFile mf;
        mf.path = f["path"].get<std::string>();
        mf.size = f["size"].get<u64>();
        mf.sha256_hex = f["sha256"].get<std::string>();
        if (!IsSafeRelativeManifestPathImpl(mf.path) || !IsLowerHex64(mf.sha256_hex)) {
            error = VerifyError::AssetMismatch;
            return std::nullopt;
        }
        m.files.push_back(std::move(mf));
    }
    // Reject duplicate paths
    std::vector<std::string_view> paths;
    paths.reserve(m.files.size());
    for (const auto& f : m.files) paths.push_back(f.path);
    std::ranges::sort(paths);
    if (std::ranges::adjacent_find(paths) != paths.end()) {
        error = VerifyError::AssetMismatch;
        return std::nullopt;
    }
    return m;
}

std::optional<TrustStore> ParseTrustStore(std::string_view json_bytes, VerifyError& error) {
    error = VerifyError::None;
    if (json_bytes.empty() || json_bytes.size() > MaxTrustStoreBytes) {
        error = VerifyError::TrustStoreInvalid;
        return std::nullopt;
    }
    nlohmann::json j = nlohmann::json::parse(json_bytes, nullptr, false, true);
    if (j.is_discarded() || !j.is_object()) {
        error = VerifyError::TrustStoreInvalid;
        return std::nullopt;
    }
    if (!j.contains("schema_version") || !j["schema_version"].is_number_integer() ||
        !j.contains("product") || !j["product"].is_string() || !j.contains("version") ||
        !j["version"].is_number_unsigned() || !j.contains("keys") || !j["keys"].is_array()) {
        error = VerifyError::TrustStoreInvalid;
        return std::nullopt;
    }
    TrustStore ts;
    ts.schema_version = j["schema_version"].get<int>();
    ts.product = j["product"].get<std::string>();
    ts.version = j["version"].get<u64>();
    if (ts.schema_version != 1) {
        error = VerifyError::TrustStoreInvalid;
        return std::nullopt;
    }
    for (const auto& k : j["keys"]) {
        if (!k.is_object() || !k.contains("key_id") || !k["key_id"].is_string() ||
            !k.contains("public_key") || !k["public_key"].is_string()) {
            error = VerifyError::TrustStoreInvalid;
            return std::nullopt;
        }
        TrustKey tk;
        tk.key_id = k["key_id"].get<std::string>();
        const auto pk = UpdateCrypto::ParsePublicKeyHex(k["public_key"].get<std::string>());
        if (!pk) {
            error = VerifyError::TrustStoreInvalid;
            return std::nullopt;
        }
        tk.public_key = *pk;
        tk.revoked = k.value("revoked", false);
        tk.expires_at = k.value("expires_at", std::string{});
        ts.keys.push_back(std::move(tk));
    }
    if (ts.keys.empty()) {
        error = VerifyError::TrustStoreInvalid;
        return std::nullopt;
    }
    return ts;
}

bool VerifyManifestSignature(std::span<const u8> manifest_bytes,
                             std::span<const u8, UpdateCrypto::Ed25519SignatureSize> signature,
                             const TrustStore& trust, std::string_view key_id,
                             VerifyError& error) {
    error = VerifyError::None;
    const auto it = std::ranges::find_if(trust.keys, [&](const TrustKey& k) {
        return k.key_id == key_id;
    });
    if (it == trust.keys.end()) {
        error = VerifyError::UnknownKey;
        return false;
    }
    if (it->revoked) {
        error = VerifyError::RevokedKey;
        return false;
    }
    if (!UpdateCrypto::VerifyEd25519(it->public_key, manifest_bytes, signature)) {
        error = VerifyError::SignatureInvalid;
        return false;
    }
    return true;
}

bool IsSafeRelativeManifestPath(std::string_view path) {
    return IsSafeRelativeManifestPathImpl(path);
}

bool ValidateManifestFileInventory(const UpdateManifest& manifest, VerifyError& error) {
    error = VerifyError::None;
    if (manifest.files.empty()) {
        error = VerifyError::InvalidFormat;
        return false;
    }
    std::vector<std::string_view> paths;
    paths.reserve(manifest.files.size());
    for (const auto& f : manifest.files) {
        if (!IsSafeRelativeManifestPathImpl(f.path) || !IsLowerHex64(f.sha256_hex)) {
            error = VerifyError::AssetMismatch;
            return false;
        }
        paths.push_back(f.path);
    }
    std::ranges::sort(paths);
    if (std::ranges::adjacent_find(paths) != paths.end()) {
        error = VerifyError::AssetMismatch;
        return false;
    }
    return true;
}

bool ValidateManifestForRelease(const UpdateManifest& manifest, std::string_view expected_product,
                                std::string_view expected_platform, std::string_view expected_tag,
                                std::string_view expected_version, std::string_view expected_channel,
                                std::string_view expected_asset_name, u64 expected_asset_size,
                                std::string_view expected_sha256_hex, VerifyError& error) {
    error = VerifyError::None;
    if (manifest.product != expected_product) {
        error = VerifyError::ProductMismatch;
        return false;
    }
    if (manifest.platform != expected_platform) {
        error = VerifyError::PlatformMismatch;
        return false;
    }
    if (manifest.tag != expected_tag) {
        error = VerifyError::TagMismatch;
        return false;
    }
    if (manifest.version != expected_version) {
        error = VerifyError::VersionMismatch;
        return false;
    }
    if (manifest.channel != expected_channel) {
        error = VerifyError::ChannelMismatch;
        return false;
    }
    if (manifest.asset.name != expected_asset_name) {
        error = VerifyError::AssetMismatch;
        return false;
    }
    if (manifest.asset.size != expected_asset_size) {
        error = VerifyError::SizeMismatch;
        return false;
    }
    if (manifest.asset.sha256_hex != expected_sha256_hex) {
        error = VerifyError::HashMismatch;
        return false;
    }
    if (!ValidateManifestFileInventory(manifest, error)) {
        return false;
    }
    return true;
}

} // namespace UpdateManifest
