// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend_common/update/verify.h"

#include <algorithm>
#include <fstream>
#include <memory>
#include <vector>

#include <openssl/evp.h>

#include "frontend_common/update/crypto.h"

namespace fs = std::filesystem;

namespace UpdateVerify {

std::optional<std::string> Sha256File(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!ctx || EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) != 1) return std::nullopt;
    std::vector<u8> buf(1024 * 1024);
    while (in) {
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        const auto got = in.gcount();
        if (got > 0 && EVP_DigestUpdate(ctx.get(), buf.data(), static_cast<size_t>(got)) != 1) {
            return std::nullopt;
        }
    }
    UpdateCrypto::Sha256Digest digest{};
    unsigned int len = 0;
    if (EVP_DigestFinal_ex(ctx.get(), digest.data(), &len) != 1 || len != digest.size()) {
        return std::nullopt;
    }
    return UpdateCrypto::ToHex(digest);
}

bool VerifyArchiveHash(const fs::path& path, std::string_view expected_hex, u64 expected_size) {
    std::error_code ec;
    const auto actual_size = fs::file_size(path, ec);
    if (ec || actual_size != expected_size) return false;
    const auto actual = Sha256File(path);
    return actual && *actual == expected_hex;
}

std::optional<UpdateManifest::UpdateManifest> VerifyManifestBytes(
    std::span<const u8> manifest_bytes, std::span<const u8> signature_bytes,
    const UpdateManifest::TrustStore& trust_store, UpdateManifest::VerifyError& error) {
    error = UpdateManifest::VerifyError::None;
    if (signature_bytes.size() != UpdateCrypto::Ed25519SignatureSize) {
        error = UpdateManifest::VerifyError::SignatureInvalid;
        return std::nullopt;
    }
    auto manifest = UpdateManifest::ParseManifest(
        std::string_view(reinterpret_cast<const char*>(manifest_bytes.data()), manifest_bytes.size()), error);
    if (!manifest) return std::nullopt;
    if (trust_store.product != manifest->product) {
        error = UpdateManifest::VerifyError::ProductMismatch;
        return std::nullopt;
    }
    std::array<u8, UpdateCrypto::Ed25519SignatureSize> sig{};
    std::copy_n(signature_bytes.begin(), sig.size(), sig.begin());
    if (!UpdateManifest::VerifyManifestSignature(manifest_bytes, sig, trust_store, manifest->key_id, error)) {
        return std::nullopt;
    }
    return manifest;
}

std::optional<UpdateManifest::TrustStore> VerifyTrustStoreBytes(
    std::span<const u8> trust_store_bytes, std::span<const u8> signature_bytes,
    const UpdateCrypto::PublicKey& root_public_key, UpdateManifest::VerifyError& error) {
    error = UpdateManifest::VerifyError::None;
    if (signature_bytes.size() != UpdateCrypto::Ed25519SignatureSize) {
        error = UpdateManifest::VerifyError::SignatureInvalid;
        return std::nullopt;
    }
    auto ts = UpdateManifest::ParseTrustStore(
        std::string_view(reinterpret_cast<const char*>(trust_store_bytes.data()), trust_store_bytes.size()), error);
    if (!ts) return std::nullopt;

    std::array<u8, UpdateCrypto::Ed25519SignatureSize> sig{};
    std::copy_n(signature_bytes.begin(), sig.size(), sig.begin());
    if (!UpdateCrypto::VerifyEd25519(root_public_key, trust_store_bytes, sig)) {
        error = UpdateManifest::VerifyError::SignatureInvalid;
        return std::nullopt;
    }
    return ts;
}

bool IsTrustStoreVersionAccepted(u64 candidate_version, u64 cached_version) {
    if (candidate_version == 0) return false;
    // Allow equal for idempotent refresh; reject downgrade.
    return candidate_version >= cached_version;
}

} // namespace UpdateVerify
