// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <string_view>

#include "frontend_common/update/crypto.h"

namespace UpdateTrust {

// Production root public key is embedded. Discovery fails closed until the
// trust store and manifest are verified against it.
inline constexpr std::string_view kEmbeddedRootPublicKeyHex = "7e8231383a2383a4abc24cb0e65f032e4251297e81318a1a6813ce930d805df8";
inline constexpr std::string_view kTrustStoreAssetName = "zenchii-trust-store.json";
inline constexpr std::string_view kTrustStoreSignatureAssetName = "zenchii-trust-store.json.sig";
inline constexpr std::string_view kManifestAssetName = "zenchii-update-manifest.json";
inline constexpr std::string_view kManifestSignatureAssetName = "zenchii-update-manifest.json.sig";

inline bool ProductionTrustProvisioned() {
    return kEmbeddedRootPublicKeyHex.size() == 64;
}

inline std::optional<UpdateCrypto::PublicKey> EmbeddedRootPublicKey() {
    if (!ProductionTrustProvisioned()) {
        return std::nullopt;
    }
    return UpdateCrypto::ParsePublicKeyHex(kEmbeddedRootPublicKeyHex);
}

} // namespace UpdateTrust
