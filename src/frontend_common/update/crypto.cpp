// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend_common/update/crypto.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <span>

#include <openssl/evp.h>

#include <fmt/format.h>

namespace UpdateCrypto {

namespace {

int HexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

template <size_t N>
std::optional<std::array<u8, N>> ParseFixedHex(std::string_view hex) {
    if (hex.size() != N * 2) {
        return std::nullopt;
    }
    std::array<u8, N> out{};
    for (size_t i = 0; i < N; ++i) {
        const int hi = HexNibble(hex[i * 2]);
        const int lo = HexNibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return std::nullopt;
        }
        out[i] = static_cast<u8>((hi << 4) | lo);
    }
    return out;
}

} // namespace

std::optional<PublicKey> ParsePublicKeyHex(std::string_view hex) {
    return ParseFixedHex<Ed25519PublicKeySize>(hex);
}

std::optional<Signature> ParseSignatureHex(std::string_view hex) {
    return ParseFixedHex<Ed25519SignatureSize>(hex);
}

std::optional<Sha256Digest> ParseSha256Hex(std::string_view hex) {
    return ParseFixedHex<Sha256DigestSize>(hex);
}

std::string ToHex(std::span<const u8> bytes) {
    std::string out;
    out.reserve(bytes.size() * 2);
    for (u8 b : bytes) {
        out += fmt::format("{:02x}", b);
    }
    return out;
}

std::optional<Sha256Digest> Sha256(std::span<const u8> data) {
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!ctx) {
        return std::nullopt;
    }
    Sha256Digest digest{};
    unsigned int len = 0;
    if (EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(ctx.get(), data.data(), data.size()) != 1 ||
        EVP_DigestFinal_ex(ctx.get(), digest.data(), &len) != 1 || len != Sha256DigestSize) {
        return std::nullopt;
    }
    return digest;
}

bool VerifyEd25519(std::span<const u8, Ed25519PublicKeySize> public_key,
                   std::span<const u8> message,
                   std::span<const u8, Ed25519SignatureSize> signature) {
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> pkey(
        EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, public_key.data(), public_key.size()),
        EVP_PKEY_free);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!pkey || !ctx) {
        return false;
    }
    if (EVP_DigestVerifyInit(ctx.get(), nullptr, nullptr, nullptr, pkey.get()) != 1) {
        return false;
    }
    const int ok = EVP_DigestVerify(ctx.get(), signature.data(), signature.size(), message.data(),
                                    message.size());
    return ok == 1;
}

bool SignEd25519(std::span<const u8, Ed25519PublicKeySize> /*public_key*/,
                 std::span<const u8, 32> private_key_seed, std::span<const u8> message,
                 std::span<u8, Ed25519SignatureSize> out_signature) {
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> pkey(
        EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, nullptr, private_key_seed.data(),
                                     private_key_seed.size()),
        EVP_PKEY_free);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!pkey || !ctx) {
        return false;
    }
    if (EVP_DigestSignInit(ctx.get(), nullptr, nullptr, nullptr, pkey.get()) != 1) {
        return false;
    }
    size_t sig_len = out_signature.size();
    if (EVP_DigestSign(ctx.get(), out_signature.data(), &sig_len, message.data(), message.size()) !=
        1) {
        return false;
    }
    return sig_len == out_signature.size();
}

} // namespace UpdateCrypto
