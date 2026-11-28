// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Offline release asset signing/verification helper. Private keys are read from PEM files supplied
// by the operator; nothing here generates keys, embeds secrets, publishes assets, or contacts a
// network. Both `make` and `verify` are explicit commands so this tool cannot run accidentally.

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include <openssl/evp.h>
#include <openssl/pem.h>

#include "frontend_common/update/crypto.h"
#include "frontend_common/update/manifest.h"
#include "frontend_common/update/minizip/unzip.h"
#include "frontend_common/update/semver.h"
#include "frontend_common/update/trust_config.h"
#include "frontend_common/update/verify.h"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

using PkeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
using MdCtxPtr = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;

constexpr std::size_t kSignatureSize = UpdateCrypto::Ed25519SignatureSize;
constexpr std::size_t kPublicKeySize = UpdateCrypto::Ed25519PublicKeySize;
constexpr std::size_t kBufferSize = 64 * 1024;

struct Args {
    std::string command;
    std::map<std::string, std::string> values;
    std::set<std::string> flags;
};

int NoPasswordCallback(char*, int, int, void*) {
    return -1;
}

std::string Lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

std::string ToHex(std::span<const u8> bytes) {
    return UpdateCrypto::ToHex(bytes);
}

std::optional<std::vector<u8>> ReadFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::vector<u8>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool WriteFile(const fs::path& path, std::span<const u8> bytes) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

bool WriteText(const fs::path& path, const std::string& text) {
    const auto bytes = std::span<const u8>(reinterpret_cast<const u8*>(text.data()), text.size());
    return WriteFile(path, bytes);
}

bool Value(const Args& args, const std::string& name, std::string& out, std::string& error) {
    const auto it = args.values.find(name);
    if (it == args.values.end() || it->second.empty()) {
        error = "missing required option " + name;
        return false;
    }
    out = it->second;
    return true;
}

bool OptionalValue(const Args& args, const std::string& name, std::string fallback, std::string& out) {
    const auto it = args.values.find(name);
    out = it == args.values.end() || it->second.empty() ? std::move(fallback) : it->second;
    return true;
}

bool ParseArgs(int argc, char** argv, const std::set<std::string>& known, Args& args,
               std::string& error) {
    if (argc < 2) {
        error = "expected a command: make or verify";
        return false;
    }
    args.command = argv[1];
    for (int i = 2; i < argc; ++i) {
        const std::string_view token{argv[i]};
        if (token.size() < 3 || token.substr(0, 2) != "--") {
            error = "unexpected argument: " + std::string(token);
            return false;
        }
        const auto eq = token.find('=');
        const std::string bare_name = eq == std::string_view::npos
                                          ? std::string(token.substr(2))
                                          : std::string(token.substr(2, eq - 2));
        if (!known.contains(bare_name)) {
            error = "unknown option: " + bare_name;
            return false;
        }
        const std::string name = "--" + bare_name;
        if (eq != std::string_view::npos) {
            args.values[name] = std::string(token.substr(eq + 1));
            continue;
        }
        if (i + 1 >= argc || std::string_view{argv[i + 1]}.substr(0, 2) == "--") {
            args.flags.insert(name);
            continue;
        }
        args.values[name] = argv[++i];
    }
    return true;
}

std::optional<PkeyPtr> LoadPrivateKey(const fs::path& path, std::string& error) {
    FILE* file = std::fopen(path.string().c_str(), "rb");
    if (!file) {
        error = "cannot open private key file";
        return std::nullopt;
    }
    EVP_PKEY* raw = PEM_read_PrivateKey(file, nullptr, NoPasswordCallback, nullptr);
    std::fclose(file);
    if (!raw) {
        error = "private key file is not an unencrypted PEM key";
        return std::nullopt;
    }
    PkeyPtr pkey(raw, EVP_PKEY_free);
    if (EVP_PKEY_base_id(pkey.get()) != EVP_PKEY_ED25519) {
        error = "release signing keys must be Ed25519";
        return std::nullopt;
    }
    return pkey;
}

std::optional<PkeyPtr> LoadPublicKey(const fs::path& path, std::string& error) {
    FILE* file = std::fopen(path.string().c_str(), "rb");
    if (!file) {
        error = "cannot open public key file";
        return std::nullopt;
    }
    EVP_PKEY* raw = PEM_read_PUBKEY(file, nullptr, nullptr, nullptr);
    if (!raw) {
        std::rewind(file);
        raw = PEM_read_PrivateKey(file, nullptr, NoPasswordCallback, nullptr);
    }
    std::fclose(file);
    if (!raw) {
        error = "public key file is not a PEM public key or unencrypted private key";
        return std::nullopt;
    }
    PkeyPtr pkey(raw, EVP_PKEY_free);
    if (EVP_PKEY_base_id(pkey.get()) != EVP_PKEY_ED25519) {
        error = "release trust keys must be Ed25519";
        return std::nullopt;
    }
    return pkey;
}

std::optional<std::array<u8, kPublicKeySize>> RawPublicKey(EVP_PKEY* pkey, std::string& error) {
    std::array<u8, kPublicKeySize> out{};
    std::size_t size = out.size();
    if (EVP_PKEY_get_raw_public_key(pkey, out.data(), &size) != 1 || size != out.size()) {
        error = "could not extract raw Ed25519 public key";
        return std::nullopt;
    }
    return out;
}

bool SignBytes(EVP_PKEY* pkey, std::span<const u8> data, std::array<u8, kSignatureSize>& out,
               std::string& error) {
    MdCtxPtr ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!ctx || EVP_DigestSignInit(ctx.get(), nullptr, nullptr, nullptr, pkey) != 1) {
        error = "could not initialize Ed25519 signing";
        return false;
    }
    std::size_t size = out.size();
    if (EVP_DigestSign(ctx.get(), out.data(), &size, data.data(), data.size()) != 1 ||
        size != out.size()) {
        error = "Ed25519 signing failed";
        return false;
    }
    return true;
}

struct DigestState {
    MdCtxPtr ctx{EVP_MD_CTX_new(), EVP_MD_CTX_free};
    bool ok = false;
    DigestState() {
        ok = ctx && EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) == 1;
    }
    void Update(std::span<const u8> bytes) {
        if (ok && !bytes.empty()) {
            ok = EVP_DigestUpdate(ctx.get(), bytes.data(), bytes.size()) == 1;
        }
    }
    bool Finish(std::array<u8, 32>& out) {
        if (!ok) {
            return false;
        }
        unsigned int size = 0;
        if (EVP_DigestFinal_ex(ctx.get(), out.data(), &size) != 1 || size != out.size()) {
            return false;
        }
        ok = false;
        return true;
    }
};

bool HashFile(const fs::path& path, std::array<u8, 32>& out, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "cannot open asset for hashing";
        return false;
    }
    DigestState digest;
    std::array<char, kBufferSize> buffer{};
    while (in) {
        in.read(buffer.data(), buffer.size());
        const auto count = static_cast<std::size_t>(in.gcount());
        if (count > 0) {
            digest.Update(std::span<const u8>(reinterpret_cast<const u8*>(buffer.data()), count));
        }
    }
    if (!in.eof() || !digest.Finish(out)) {
        error = "asset hashing failed";
        return false;
    }
    return true;
}

struct ZipEntry {
    std::string path;
    std::uint64_t size{};
    std::string sha256_hex;
};

bool ReadZipInventory(const fs::path& zip_path, std::vector<ZipEntry>& out, std::string& error) {
    unzFile zip = unzOpen(zip_path.string().c_str());
    if (!zip) {
        error = "cannot open release ZIP";
        return false;
    }

    bool ok = true;
    std::set<std::string> seen;
    std::array<char, 1024> name_buffer{};
    for (int status = unzGoToFirstFile(zip); status == UNZ_OK; status = unzGoToNextFile(zip)) {
        unz_file_info64 info{};
        name_buffer.fill('\0');
        if (unzGetCurrentFileInfo64(zip, &info, name_buffer.data(),
                                    static_cast<uLong>(name_buffer.size()), nullptr, 0, nullptr,
                                    0) != UNZ_OK) {
            error = "cannot read ZIP entry metadata";
            ok = false;
            break;
        }
        std::string name{name_buffer.data()};
        std::replace(name.begin(), name.end(), '\\', '/');
        if (name.empty()) {
            error = "ZIP contains an unnamed entry";
            ok = false;
            break;
        }
        if ((info.flag & 1) != 0) {
            error = "encrypted ZIP entries are not allowed: " + name;
            ok = false;
            break;
        }
        const auto mode = static_cast<std::uint32_t>(info.external_fa >> 16);
        if ((mode & 0170000) == 0120000) {
            error = "symlink ZIP entries are not allowed: " + name;
            ok = false;
            break;
        }
        if (name.back() == '/') {
            if (info.uncompressed_size != 0) {
                error = "ZIP directory entry has data: " + name;
                ok = false;
                break;
            }
            continue;
        }
        if (!UpdateManifest::IsSafeRelativeManifestPath(name)) {
            error = "unsafe ZIP entry path: " + name;
            ok = false;
            break;
        }
        const auto key = Lower(name);
        if (!seen.insert(key).second) {
            error = "duplicate ZIP entry path: " + name;
            ok = false;
            break;
        }
        if (unzOpenCurrentFile(zip) != UNZ_OK) {
            error = "cannot open ZIP entry: " + name;
            ok = false;
            break;
        }

        DigestState digest;
        std::array<char, kBufferSize> buffer{};
        std::uint64_t total = 0;
        int read = 0;
        while ((read = unzReadCurrentFile(zip, buffer.data(), static_cast<unsigned>(buffer.size()))) > 0) {
            total += static_cast<std::uint64_t>(read);
            digest.Update(std::span<const u8>(reinterpret_cast<const u8*>(buffer.data()),
                                              static_cast<std::size_t>(read)));
        }
        const int close_status = unzCloseCurrentFile(zip);
        if (read < 0 || close_status != UNZ_OK) {
            error = "cannot read ZIP entry: " + name;
            ok = false;
            break;
        }
        if (total != static_cast<std::uint64_t>(info.uncompressed_size)) {
            error = "ZIP entry size mismatch: " + name;
            ok = false;
            break;
        }
        std::array<u8, 32> hash{};
        if (!digest.Finish(hash)) {
            error = "ZIP entry hashing failed: " + name;
            ok = false;
            break;
        }
        out.push_back({name, total, ToHex(hash)});
    }
    unzClose(zip);
    if (!ok) {
        return false;
    }
    std::sort(out.begin(), out.end(), [](const ZipEntry& lhs, const ZipEntry& rhs) {
        return lhs.path < rhs.path;
    });
    return true;
}

std::vector<u8> ToBytes(const std::string& text) {
    return {text.begin(), text.end()};
}

bool ParseNumber(const std::string& text, std::uint64_t& out, std::string& error) {
    try {
        std::size_t used = 0;
        const auto value = std::stoull(text, &used, 10);
        if (used != text.size() || value == 0) {
            error = "invalid unsigned integer: " + text;
            return false;
        }
        out = value;
        return true;
    } catch (...) {
        error = "invalid unsigned integer: " + text;
        return false;
    }
}

void PrintUsage() {
    std::cerr
        << "Usage:\n"
        << "  zenchii-update-sign make --zip <asset.zip> --version <semver> --tag <vX.Y.Z>\n"
        << "      --channel <stable|early-access> --platform <platform>\n"
        << "      --min-updater-version <semver> --release-key-id <id>\n"
        << "      --release-key <release-private.pem> --root-key <root-private.pem>\n"
        << "      --trust-version <positive-integer> --out <output-dir> [--asset-name <name>]\n"
        << "      [--release-key-expires <RFC3339>]\n"
        << "  zenchii-update-sign verify --zip <asset.zip> --out <output-dir>\n"
        << "      --root-public-key <root-public-or-private.pem> --version <semver>\n"
        << "      --tag <vX.Y.Z> --channel <stable|early-access> --platform <platform>\n"
        << "      [--asset-name <name>]\n";
}

int Make(const Args& args) {
    std::string error;
    std::string zip_text;
    std::string version;
    std::string tag;
    std::string channel_text;
    std::string platform;
    std::string min_updater;
    std::string key_id;
    std::string release_key_path;
    std::string root_key_path;
    std::string trust_version_text;
    std::string out_text;
    std::string asset_name;
    std::string expires;
    if (!Value(args, "--zip", zip_text, error) || !Value(args, "--version", version, error) ||
        !Value(args, "--tag", tag, error) || !Value(args, "--channel", channel_text, error) ||
        !Value(args, "--platform", platform, error) ||
        !Value(args, "--min-updater-version", min_updater, error) ||
        !Value(args, "--release-key-id", key_id, error) ||
        !Value(args, "--release-key", release_key_path, error) ||
        !Value(args, "--root-key", root_key_path, error) ||
        !Value(args, "--trust-version", trust_version_text, error) ||
        !Value(args, "--out", out_text, error)) {
        std::cerr << error << '\n';
        return 2;
    }
    OptionalValue(args, "--asset-name", fs::path(zip_text).filename().string(), asset_name);
    OptionalValue(args, "--release-key-expires", "", expires);

    const auto channel = UpdateChecker::ParseChannel(channel_text);
    if (!channel) {
        std::cerr << "unsupported channel: " << channel_text << '\n';
        return 2;
    }
    const auto channel_name = std::string(UpdateChecker::ChannelName(*channel));
    if (key_id.empty()) {
        std::cerr << "--release-key-id must not be empty\n";
        return 2;
    }

    std::uint64_t trust_version = 0;
    if (!ParseNumber(trust_version_text, trust_version, error)) {
        std::cerr << error << '\n';
        return 2;
    }

    auto release_key = LoadPrivateKey(release_key_path, error);
    if (!release_key) {
        std::cerr << error << '\n';
        return 1;
    }
    auto root_key = LoadPrivateKey(root_key_path, error);
    if (!root_key) {
        std::cerr << error << '\n';
        return 1;
    }
    const auto release_public = RawPublicKey(release_key->get(), error);
    if (!release_public) {
        std::cerr << error << '\n';
        return 1;
    }

    std::array<u8, 32> asset_hash{};
    if (!HashFile(zip_text, asset_hash, error)) {
        std::cerr << error << '\n';
        return 1;
    }
    std::vector<ZipEntry> entries;
    if (!ReadZipInventory(zip_text, entries, error)) {
        std::cerr << error << '\n';
        return 1;
    }

    json files = json::array();
    for (const auto& entry : entries) {
        files.push_back({{"path", entry.path}, {"size", entry.size}, {"sha256", entry.sha256_hex}});
    }
    const std::uint64_t zip_size = fs::file_size(zip_text);
    const json manifest_json = {
        {"schema_version", 1},
        {"product", "zenchii"},
        {"version", version},
        {"tag", tag},
        {"channel", channel_name},
        {"platform", platform},
        {"min_updater_version", min_updater},
        {"key_id", key_id},
        {"asset", {{"name", asset_name}, {"size", zip_size}, {"sha256", ToHex(asset_hash)}}},
        {"files", files},
    };
    const auto manifest_text = manifest_json.dump(2);

    json key_json = {{"key_id", key_id}, {"public_key", ToHex(*release_public)}, {"revoked", false}};
    if (!expires.empty()) {
        key_json["expires_at"] = expires;
    }
    const json trust_json = {{"schema_version", 1},
                             {"product", "zenchii"},
                             {"version", trust_version},
                             {"keys", json::array({key_json})}};
    const auto trust_text = trust_json.dump(2);

    std::array<u8, kSignatureSize> manifest_sig{};
    std::array<u8, kSignatureSize> trust_sig{};
    if (!SignBytes(release_key->get(), ToBytes(manifest_text), manifest_sig, error) ||
        !SignBytes(root_key->get(), ToBytes(trust_text), trust_sig, error)) {
        std::cerr << error << '\n';
        return 1;
    }

    const fs::path out{out_text};
    const fs::path manifest_path = out / std::string(UpdateTrust::kManifestAssetName);
    const fs::path manifest_sig_path = out / std::string(UpdateTrust::kManifestSignatureAssetName);
    const fs::path trust_path = out / std::string(UpdateTrust::kTrustStoreAssetName);
    const fs::path trust_sig_path = out / std::string(UpdateTrust::kTrustStoreSignatureAssetName);
    const std::string sidecar = ToHex(asset_hash) + "  " + asset_name + "\n";
    if (!WriteText(manifest_path, manifest_text) ||
        !WriteFile(manifest_sig_path, manifest_sig) || !WriteText(trust_path, trust_text) ||
        !WriteFile(trust_sig_path, trust_sig) ||
        !WriteText(out / (asset_name + ".sha256"), sidecar)) {
        std::cerr << "could not write signed update assets\n";
        return 1;
    }

    std::cout << "Wrote signed update assets to " << out << '\n'
              << "  asset: " << asset_name << " (" << zip_size << " bytes)\n"
              << "  sha256: " << ToHex(asset_hash) << '\n'
              << "  channel: " << channel_name << "  key_id: " << key_id
              << "  trust_version: " << trust_version << '\n';
    return 0;
}

int Verify(const Args& args) {
    std::string error;
    std::string zip_text;
    std::string out_text;
    std::string root_key_text;
    std::string version;
    std::string tag;
    std::string channel_text;
    std::string platform;
    std::string asset_name;
    if (!Value(args, "--zip", zip_text, error) || !Value(args, "--out", out_text, error) ||
        !Value(args, "--root-public-key", root_key_text, error) ||
        !Value(args, "--version", version, error) || !Value(args, "--tag", tag, error) ||
        !Value(args, "--channel", channel_text, error) || !Value(args, "--platform", platform, error)) {
        std::cerr << error << '\n';
        return 2;
    }
    OptionalValue(args, "--asset-name", fs::path(zip_text).filename().string(), asset_name);
    const auto channel = UpdateChecker::ParseChannel(channel_text);
    if (!channel) {
        std::cerr << "unsupported channel: " << channel_text << '\n';
        return 2;
    }

    auto root_key = LoadPublicKey(root_key_text, error);
    if (!root_key) {
        std::cerr << error << '\n';
        return 1;
    }
    const auto root_public = RawPublicKey(root_key->get(), error);
    if (!root_public) {
        std::cerr << error << '\n';
        return 1;
    }

    const fs::path out{out_text};
    const auto manifest_bytes = ReadFile(out / std::string(UpdateTrust::kManifestAssetName));
    const auto manifest_sig = ReadFile(out / std::string(UpdateTrust::kManifestSignatureAssetName));
    const auto trust_bytes = ReadFile(out / std::string(UpdateTrust::kTrustStoreAssetName));
    const auto trust_sig = ReadFile(out / std::string(UpdateTrust::kTrustStoreSignatureAssetName));
    if (!manifest_bytes || !manifest_sig || !trust_bytes || !trust_sig) {
        std::cerr << "one or more signed update assets are missing\n";
        return 1;
    }

    UpdateManifest::VerifyError verr{};
    if (!UpdateVerify::VerifyTrustStoreBytes(*trust_bytes, *trust_sig, *root_public, verr)) {
        std::cerr << "trust store verification failed\n";
        return 1;
    }
    const auto trust = UpdateManifest::ParseTrustStore(
        std::string_view(reinterpret_cast<const char*>(trust_bytes->data()), trust_bytes->size()), verr);
    if (!trust) {
        std::cerr << "trust store parse failed\n";
        return 1;
    }
    const auto manifest = UpdateManifest::ParseManifest(
        std::string_view(reinterpret_cast<const char*>(manifest_bytes->data()), manifest_bytes->size()),
        verr);
    if (!manifest) {
        std::cerr << "manifest parse failed\n";
        return 1;
    }
    if (manifest_sig->size() != kSignatureSize) {
        std::cerr << "manifest signature has the wrong size\n";
        return 1;
    }
    std::array<u8, kSignatureSize> manifest_signature{};
    std::copy_n(manifest_sig->begin(), manifest_signature.size(), manifest_signature.begin());
    if (!UpdateManifest::VerifyManifestSignature(*manifest_bytes, manifest_signature, *trust,
                                                 manifest->key_id, verr)) {
        std::cerr << "manifest signature verification failed\n";
        return 1;
    }

    std::array<u8, 32> asset_hash{};
    if (!HashFile(zip_text, asset_hash, error)) {
        std::cerr << error << '\n';
        return 1;
    }
    const auto zip_size = fs::file_size(zip_text);
    const auto channel_name = std::string(UpdateChecker::ChannelName(*channel));
    if (!UpdateManifest::ValidateManifestForRelease(*manifest, UpdateManifest::ProductId, platform,
                                                    tag, version, channel_name, asset_name, zip_size,
                                                    ToHex(asset_hash), verr)) {
        std::cerr << "manifest does not match the release asset\n";
        return 1;
    }
    if (!UpdateManifest::ValidateManifestFileInventory(*manifest, verr)) {
        std::cerr << "manifest file inventory is invalid\n";
        return 1;
    }

    std::vector<ZipEntry> entries;
    if (!ReadZipInventory(zip_text, entries, error)) {
        std::cerr << error << '\n';
        return 1;
    }
    if (entries.size() != manifest->files.size()) {
        std::cerr << "manifest file count does not match the ZIP\n";
        return 1;
    }
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].path != manifest->files[i].path || entries[i].size != manifest->files[i].size ||
            entries[i].sha256_hex != manifest->files[i].sha256_hex) {
            std::cerr << "manifest file inventory does not match the ZIP at " << entries[i].path << '\n';
            return 1;
        }
    }

    std::cout << "Signed update assets verified for " << tag << ' ' << platform << ' ' << channel_name
              << '\n';
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const std::set<std::string> known = {
        "zip", "version", "tag", "channel", "platform", "min-updater-version",
        "release-key-id", "release-key", "root-key", "trust-version", "out",
        "asset-name", "release-key-expires", "root-public-key"};
    Args args;
    std::string error;
    if (!ParseArgs(argc, argv, known, args, error)) {
        std::cerr << error << '\n';
        PrintUsage();
        return 2;
    }
    if (args.command == "make") {
        return Make(args);
    }
    if (args.command == "verify") {
        return Verify(args);
    }
    std::cerr << "unknown command: " << args.command << '\n';
    PrintUsage();
    return 2;
}
