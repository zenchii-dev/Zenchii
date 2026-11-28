// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"

namespace UpdateCrypto {

constexpr size_t Ed25519PublicKeySize = 32;
constexpr size_t Ed25519SignatureSize = 64;
constexpr size_t Sha256DigestSize = 32;

using PublicKey = std::array<u8, Ed25519PublicKeySize>;
using Signature = std::array<u8, Ed25519SignatureSize>;
using Sha256Digest = std::array<u8, Sha256DigestSize>;

[[nodiscard]] std::optional<PublicKey> ParsePublicKeyHex(std::string_view hex);
[[nodiscard]] std::optional<Signature> ParseSignatureHex(std::string_view hex);
[[nodiscard]] std::optional<Sha256Digest> ParseSha256Hex(std::string_view hex);
[[nodiscard]] std::string ToHex(std::span<const u8> bytes);

[[nodiscard]] std::optional<Sha256Digest> Sha256(std::span<const u8> data);
[[nodiscard]] bool VerifyEd25519(std::span<const u8, Ed25519PublicKeySize> public_key,
                                 std::span<const u8> message,
                                 std::span<const u8, Ed25519SignatureSize> signature);

// For offline signing tool / tests only. Not used by updater verification.
[[nodiscard]] bool SignEd25519(std::span<const u8, Ed25519PublicKeySize> public_key,
                               std::span<const u8, 32> private_key_seed,
                               std::span<const u8> message,
                               std::span<u8, Ed25519SignatureSize> out_signature);

} // namespace UpdateCrypto
