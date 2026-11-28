// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include "frontend_common/update/crypto.h"
#include "frontend_common/update/manifest.h"
#include "frontend_common/update/verify.h"

using namespace UpdateCrypto;
using namespace UpdateManifest;
#include <openssl/evp.h>
#include <memory>

TEST_CASE("SHA256 known value", "[update][crypto]") {
    const std::string msg = "abc";
    auto d = Sha256(std::span<const u8>(reinterpret_cast<const u8*>(msg.data()), msg.size()));
    REQUIRE(d);
    CHECK(ToHex(*d) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST_CASE("Ed25519 sign/verify roundtrip", "[update][crypto]") {
    // RFC8032 test vector seed (test-only fixture)
    const auto seed = ParseSha256Hex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
    // The above is not a real seed; generate deterministic via known seed bytes
    std::array<u8, 32> priv{};
    for (size_t i = 0; i < 32; ++i) priv[i] = static_cast<u8>(i + 1);
    // derive public key by signing? easier: use EVP to get raw pub
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> pkey(
        EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, nullptr, priv.data(), priv.size()), EVP_PKEY_free);
    REQUIRE(pkey);
    std::array<u8, 32> pub{};
    size_t pub_len = pub.size();
    REQUIRE(EVP_PKEY_get_raw_public_key(pkey.get(), pub.data(), &pub_len) == 1);
    REQUIRE(pub_len == 32);

    const std::string msg = "manifest-bytes";
    std::array<u8, 64> sig{};
    REQUIRE(SignEd25519(pub, priv, std::span<const u8>(reinterpret_cast<const u8*>(msg.data()), msg.size()), sig));
    CHECK(VerifyEd25519(pub, std::span<const u8>(reinterpret_cast<const u8*>(msg.data()), msg.size()), sig));

    sig[0] ^= 0x01;
    CHECK_FALSE(VerifyEd25519(pub, std::span<const u8>(reinterpret_cast<const u8*>(msg.data()), msg.size()), sig));
}

TEST_CASE("Manifest parse and validation", "[update][manifest]") {
    const std::string json = R"({
      "schema_version":1,
      "product":"zenchii",
      "version":"0.2.0",
      "tag":"v0.2.0",
      "channel":"early-access",
      "platform":"windows-x86_64",
      "min_updater_version":"0.2.0",
      "key_id":"test-key-1",
      "asset":{"name":"Zenchii-0.2.0-windows-x64.zip","size":123,"sha256":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},
      "files":[{"path":"Zenchii.exe","size":10,"sha256":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"}]
    })";
    VerifyError err{};
    auto m = ParseManifest(json, err);
    REQUIRE(m);
    CHECK(err == VerifyError::None);
    CHECK(m->product == "zenchii");
    CHECK(m->asset.size == 123);
    REQUIRE(m->files.size() == 1);
    CHECK(m->files[0].path == "Zenchii.exe");

    VerifyError verr{};
    CHECK(ValidateManifestForRelease(*m, "zenchii", "windows-x86_64", "v0.2.0", "0.2.0",
                                     "early-access", "Zenchii-0.2.0-windows-x64.zip", 123,
                                     m->asset.sha256_hex, verr));
    CHECK_FALSE(ValidateManifestForRelease(*m, "zenchii", "windows-x86_64", "v0.2.0", "0.2.0",
                                           "stable", "Zenchii-0.2.0-windows-x64.zip", 123,
                                           m->asset.sha256_hex, verr));
    CHECK(verr == VerifyError::ChannelMismatch);
}

TEST_CASE("Manifest rejects malformed/unknown fields", "[update][manifest]") {
    VerifyError err{};
    CHECK_FALSE(ParseManifest("{", err));
    CHECK_FALSE(ParseManifest(R"({"schema_version":1,"product":"zenchii","version":"0.2.0","tag":"v0.2.0","channel":"stable","platform":"windows-x86_64","min_updater_version":"0.2.0","key_id":"k","asset":{"name":"a.zip","size":1,"sha256":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},"files":[{"path":"Zenchii.exe","size":1,"sha256":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"}],"extra":1})", err));
    CHECK(err == VerifyError::SchemaMismatch);
}

TEST_CASE("Manifest rejects unsafe per-file inventory paths", "[update][manifest][security]") {
    const auto base = std::string(R"({"schema_version":1,"product":"zenchii","version":"0.2.0","tag":"v0.2.0","channel":"stable","platform":"windows-x86_64","min_updater_version":"0.2.0","key_id":"k","asset":{"name":"a.zip","size":1,"sha256":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},"files":[)");
    const auto tail = std::string(R"(]})");
    for (const auto bad : {"../evil.exe","C:/evil.exe","/evil.exe","\\\\server\\share\\e.exe","Zenchii.exe:stream","..\\evil.exe","dir/../evil.exe","dir/./evil.exe","dir/ "}) {
        VerifyError err{};
        const std::string json = base + R"({"path":")" + bad + R"(","size":1,"sha256":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"})" + tail;
        CHECK_FALSE(ParseManifest(json, err));
    }
}

TEST_CASE("Trust store and manifest signature verification", "[update][manifest]") {
    std::array<u8, 32> priv{};
    for (size_t i = 0; i < 32; ++i) priv[i] = static_cast<u8>(i + 1);
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> pkey(
        EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, nullptr, priv.data(), priv.size()), EVP_PKEY_free);
    REQUIRE(pkey);
    std::array<u8, 32> pub{};
    size_t pub_len = pub.size();
    REQUIRE(EVP_PKEY_get_raw_public_key(pkey.get(), pub.data(), &pub_len) == 1);

    const std::string trust_json = std::string(R"({"schema_version":1,"product":"zenchii","version":1,"keys":[{"key_id":"k1","public_key":")") + ToHex(pub) + R"("}]})";
    VerifyError err{};
    auto ts = ParseTrustStore(trust_json, err);
    REQUIRE(ts);

    const std::string manifest = R"({"schema_version":1,"product":"zenchii","version":"0.2.0","tag":"v0.2.0","channel":"stable","platform":"windows-x86_64","min_updater_version":"0.2.0","key_id":"k1","asset":{"name":"Zenchii-0.2.0-windows-x64.zip","size":1,"sha256":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},"files":[{"path":"Zenchii.exe","size":1,"sha256":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"}]})";
    std::array<u8, 64> sig{};
    REQUIRE(SignEd25519(pub, priv, std::span<const u8>(reinterpret_cast<const u8*>(manifest.data()), manifest.size()), sig));
    CHECK(VerifyManifestSignature(std::span<const u8>(reinterpret_cast<const u8*>(manifest.data()), manifest.size()), sig, *ts, "k1", err));

    sig[0] ^= 1;
    CHECK_FALSE(VerifyManifestSignature(std::span<const u8>(reinterpret_cast<const u8*>(manifest.data()), manifest.size()), sig, *ts, "k1", err));
    CHECK(err == VerifyError::SignatureInvalid);
}

TEST_CASE("Trust store rejects replay and invalid signatures", "[update][manifest][trust]") {
    std::array<u8, 32> priv{};
    for (size_t i = 0; i < 32; ++i) priv[i] = static_cast<u8>(9 + i);
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> pkey(
        EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, nullptr, priv.data(), priv.size()), EVP_PKEY_free);
    REQUIRE(pkey);
    std::array<u8, 32> pub{};
    size_t pub_len = pub.size();
    REQUIRE(EVP_PKEY_get_raw_public_key(pkey.get(), pub.data(), &pub_len) == 1);

    const std::string trust_json = std::string(R"({"schema_version":1,"product":"zenchii","version":2,"keys":[{"key_id":"k1","public_key":")") + ToHex(pub) + R"("}]})";
    std::array<u8, 64> sig{};
    REQUIRE(SignEd25519(pub, priv, std::span<const u8>(reinterpret_cast<const u8*>(trust_json.data()), trust_json.size()), sig));

    CHECK(UpdateVerify::IsTrustStoreVersionAccepted(2, 1));
    CHECK(UpdateVerify::IsTrustStoreVersionAccepted(2, 2));
    CHECK_FALSE(UpdateVerify::IsTrustStoreVersionAccepted(1, 2));

    ::UpdateManifest::VerifyError err{};
    auto ts = UpdateVerify::VerifyTrustStoreBytes(
        std::span<const u8>(reinterpret_cast<const u8*>(trust_json.data()), trust_json.size()),
        std::span<const u8>(sig.data(), sig.size()), pub, err);
    REQUIRE(ts);
    sig[0] ^= 1;
    CHECK_FALSE(UpdateVerify::VerifyTrustStoreBytes(
        std::span<const u8>(reinterpret_cast<const u8*>(trust_json.data()), trust_json.size()),
        std::span<const u8>(sig.data(), sig.size()), pub, err));
    CHECK(err == ::UpdateManifest::VerifyError::SignatureInvalid);
}
