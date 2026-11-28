// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend_common/update_checker.h"

#include <charconv>
#include <utility>
#include <vector>

#include "common/logging.h"
#include "common/scm_rev.h"
#include "frontend_common/update/install_state.h"
#include "frontend_common/update/trust_config.h"
#include "frontend_common/update/verify.h"

namespace UpdateChecker {

#if defined(ZENCHII_TEST_UPDATE_TRUST)
namespace Test {
namespace {
std::string g_build_tag_override;
} // namespace
void SetBuildTag(std::string tag) {
    g_build_tag_override = std::move(tag);
}
void ClearBuildTag() {
    g_build_tag_override.clear();
}
} // namespace Test
#endif

namespace {

std::string_view BuildTag() {
#if defined(ZENCHII_TEST_UPDATE_TRUST)
    if (!Test::g_build_tag_override.empty()) {
        return Test::g_build_tag_override;
    }
#endif
    return Common::g_build_release_tag;
}

std::optional<u64> ParseBuildNumber(std::string_view tag) {
    constexpr std::string_view prefix = "build-";
    if (!tag.starts_with(prefix)) {
        return std::nullopt;
    }
    tag.remove_prefix(prefix.size());
    u64 number{};
    const auto [end, error] = std::from_chars(tag.data(), tag.data() + tag.size(), number);
    if (error != std::errc{} || end != tag.data() + tag.size() || number == 0) {
        return std::nullopt;
    }
    return number;
}

bool IsSemVerTag(std::string_view tag) {
    return ParseSemVer(tag).has_value();
}

bool ReleaseMatchesChannel(const Common::Net::Release& release, UpdateChannel channel) {
    const auto semver = ParseSemVer(release.tag);
    if (!semver) {
        return false;
    }
    if (channel == UpdateChannel::Stable) {
        return !release.prerelease && !semver->IsPrerelease();
    }
    // Early Access accepts prereleases and stable releases.
    return release.prerelease == semver->IsPrerelease() || !semver->IsPrerelease();
}

bool RepoMatches(const Common::Net::Release& release) {
    // Release must come from configured repo; API filter is primary, this is defense-in-depth.
    const std::string expected_repo = Common::g_build_auto_update_stable_repo;
    if (expected_repo.empty()) {
        return false;
    }
    return release.html_url.find(expected_repo) != std::string::npos ||
           release.base_download_url.find('/' + expected_repo + "/releases/download/") == 0;
}

} // namespace

Failure ClassifyFailure(int status) {
    if (status == 403 || status == 429) {
        return Failure::RateLimited;
    }
    return status >= 400 ? Failure::Http : Failure::Network;
}

bool IsReleaseBuild(std::string_view build_tag, std::string_view platform) {
    if (platform.empty()) {
        return false;
    }
    return ParseBuildNumber(build_tag).has_value() || IsSemVerTag(build_tag);
}

std::optional<Common::Net::Release> SelectUpdate(std::span<const Common::Net::Release> releases,
                                                 std::string_view build_tag,
                                                 std::string_view platform,
                                                 Common::Net::LinuxPackage package) {
    // Legacy behavior for existing build-N tests.
    auto newest = ParseBuildNumber(build_tag);
    if (!newest) {
        return std::nullopt;
    }

    const Common::Net::Release* selected = nullptr;
    for (const auto& release : releases) {
        const auto number = ParseBuildNumber(release.tag);
        if (number && *number > *newest && !release.GetPlatformAssets(platform, package).empty()) {
            newest = number;
            selected = &release;
        }
    }
    return selected ? std::make_optional(*selected) : std::nullopt;
}

std::optional<Common::Net::Release> SelectUpdate(std::span<const Common::Net::Release> releases,
                                                 std::string_view build_tag,
                                                 std::string_view platform,
                                                 UpdateChannel channel,
                                                 Common::Net::LinuxPackage package) {
    const auto current = ParseSemVer(build_tag);
    if (!current) {
        return std::nullopt;
    }

    const Common::Net::Release* selected = nullptr;
    SemVer selected_version = *current;
    for (const auto& release : releases) {
        if (!RepoMatches(release)) {
            continue;
        }
        if (!ReleaseMatchesChannel(release, channel)) {
            continue;
        }
        const auto candidate = ParseSemVer(release.tag);
        if (!candidate) {
            continue;
        }
        if (CompareSemVer(*candidate, *current) <= 0) {
            continue; // never downgrade
        }
        if (release.GetPlatformAssets(platform, package).empty()) {
            continue;
        }
        if (!selected || CompareSemVer(*candidate, selected_version) > 0) {
            selected = &release;
            selected_version = *candidate;
        }
    }
    return selected ? std::make_optional(*selected) : std::nullopt;
}

namespace {

Failure MapVerifyError(UpdateManifest::VerifyError err) {
    using VE = UpdateManifest::VerifyError;
    switch (err) {
    case VE::SignatureInvalid:
        return Failure::SignatureInvalid;
    case VE::TrustStoreInvalid:
    case VE::UnknownKey:
    case VE::RevokedKey:
    case VE::NotProvisioned:
        return Failure::TrustStoreInvalid;
    case VE::ReplayDetected:
        return Failure::ReplayDetected;
    case VE::AssetMismatch:
    case VE::SizeMismatch:
    case VE::HashMismatch:
    case VE::ProductMismatch:
    case VE::PlatformMismatch:
    case VE::VersionMismatch:
    case VE::TagMismatch:
    case VE::ChannelMismatch:
    case VE::SchemaMismatch:
    case VE::InvalidFormat:
        return Failure::ManifestInvalid;
    default:
        return Failure::ManifestInvalid;
    }
}

std::optional<std::vector<u8>> FetchReleaseAssetBytes(const Common::Net::Release& release,
                                                      std::string_view name, int& status) {
    const auto asset = release.FindAsset(name);
    if (!asset) {
        status = 404;
        return std::nullopt;
    }
    const auto res = Common::Net::FetchBytes(asset->url, asset->path);
    status = res.status;
    if (!res.body) {
        return std::nullopt;
    }
    return std::vector<u8>(res.body->begin(), res.body->end());
}

} // namespace

CheckResult CheckWithTrust(UpdateChannel channel, std::span<const u8> trust_store_bytes,
                           std::span<const u8> trust_store_sig, u64 cached_trust_version) {
    if (!IsReleaseBuild(BuildTag(), Common::g_build_release_platform)) {
        return {.failure = Failure::NotReleaseBuild};
    }
    if (std::string_view{Common::g_build_auto_update_stable_repo}.empty()) {
        return {.failure = Failure::InvalidConfig, .message = "Update repository not configured"};
    }

    const auto list = Common::Net::GetReleases();
    if (!list.ok) {
        const auto failure = ClassifyFailure(list.status);
        LOG_WARNING(Frontend, "Update check failed with status {}", list.status);
        return {.failure = failure, .status = list.status};
    }

    const bool semver_build = IsSemVerTag(BuildTag());
    std::optional<Common::Net::Release> selected;
    if (semver_build) {
        selected = SelectUpdate(list.releases, BuildTag(),
                                Common::g_build_release_platform, channel,
                                Common::Net::CurrentLinuxPackage());
    } else {
        selected = SelectUpdate(list.releases, BuildTag(),
                                Common::g_build_release_platform, Common::Net::CurrentLinuxPackage());
    }
    if (!selected) {
        return {};
    }

    const auto platform_assets = selected->GetPlatformAssets(Common::g_build_release_platform,
                                                            Common::Net::CurrentLinuxPackage());
    if (platform_assets.empty()) {
        return {.failure = Failure::AssetMismatch, .message = "No platform asset"};
    }
    const auto& asset = platform_assets.front();

    // Fail closed: require manifest and signature assets.
    int status = 0;
    const auto manifest_bytes = FetchReleaseAssetBytes(*selected, UpdateTrust::kManifestAssetName, status);
    if (!manifest_bytes) {
        return {.failure = Failure::ManifestMissing, .status = status,
                .message = "Signed manifest missing"};
    }
    const auto manifest_sig = FetchReleaseAssetBytes(*selected, UpdateTrust::kManifestSignatureAssetName, status);
    if (!manifest_sig) {
        return {.failure = Failure::ManifestMissing, .status = status,
                .message = "Manifest signature missing"};
    }

    UpdateManifest::VerifyError verr{};
    UpdateManifest::TrustStore trust_store{};
    std::vector<u8> verified_ts_bytes;
    std::vector<u8> verified_ts_sig;

    const auto root = UpdateTrust::EmbeddedRootPublicKey();
    if (root) {
        std::span<const u8> ts_bytes = trust_store_bytes;
        std::span<const u8> ts_sig = trust_store_sig;
        if (ts_bytes.empty()) {
            const auto b = FetchReleaseAssetBytes(*selected, UpdateTrust::kTrustStoreAssetName, status);
            const auto s = FetchReleaseAssetBytes(*selected, UpdateTrust::kTrustStoreSignatureAssetName, status);
            if (!b || !s) {
                return {.failure = Failure::TrustStoreInvalid, .status = status,
                        .message = "Trust store missing"};
            }
            verified_ts_bytes = *b;
            verified_ts_sig = *s;
            ts_bytes = verified_ts_bytes;
            ts_sig = verified_ts_sig;
        } else {
            verified_ts_bytes.assign(trust_store_bytes.begin(), trust_store_bytes.end());
            verified_ts_sig.assign(trust_store_sig.begin(), trust_store_sig.end());
        }
        auto ts = UpdateVerify::VerifyTrustStoreBytes(ts_bytes, ts_sig, *root, verr);
        if (!ts) {
            return {.failure = MapVerifyError(verr), .message = "Trust store verification failed"};
        }
        if (!UpdateVerify::IsTrustStoreVersionAccepted(ts->version, cached_trust_version)) {
            return {.failure = Failure::ReplayDetected, .message = "Trust store replay detected"};
        }
        trust_store = std::move(*ts);
    } else {
#if defined(ZENCHII_TEST_UPDATE_TRUST)
        // Test-only path: isolated fixtures must provide a trust store signed by a key contained in that store.
        // Never compiled into production Zenchii/updater targets.
        if (trust_store_bytes.empty() || trust_store_sig.empty()) {
            return {.failure = Failure::NotProvisioned,
                    .message = "Production update trust is not provisioned"};
        }
        auto ts = UpdateManifest::ParseTrustStore(
            std::string_view(reinterpret_cast<const char*>(trust_store_bytes.data()), trust_store_bytes.size()), verr);
        if (!ts) {
            return {.failure = Failure::TrustStoreInvalid, .message = "Invalid test trust store"};
        }
        bool sig_ok = false;
        if (trust_store_sig.size() == UpdateCrypto::Ed25519SignatureSize) {
            std::array<u8, UpdateCrypto::Ed25519SignatureSize> sig{};
            std::copy_n(trust_store_sig.begin(), sig.size(), sig.begin());
            for (const auto& k : ts->keys) {
                if (k.revoked) continue;
                if (UpdateCrypto::VerifyEd25519(k.public_key, trust_store_bytes, sig)) {
                    sig_ok = true;
                    break;
                }
            }
        }
        if (!sig_ok) {
            return {.failure = Failure::TrustStoreInvalid, .message = "Test trust store signature invalid"};
        }
        if (!UpdateVerify::IsTrustStoreVersionAccepted(ts->version, cached_trust_version)) {
            return {.failure = Failure::ReplayDetected, .message = "Trust store replay detected"};
        }
        trust_store = std::move(*ts);
        verified_ts_bytes.assign(trust_store_bytes.begin(), trust_store_bytes.end());
        verified_ts_sig.assign(trust_store_sig.begin(), trust_store_sig.end());
#else
        return {.failure = Failure::NotProvisioned,
                .message = "Production update trust is not provisioned"};
#endif
    }

    auto manifest = UpdateVerify::VerifyManifestBytes(*manifest_bytes, *manifest_sig, trust_store, verr);
    if (!manifest) {
        return {.failure = MapVerifyError(verr), .message = "Manifest verification failed"};
    }

    // Bind manifest to selected release + asset metadata.
    const auto parsed_version = ParseSemVer(selected->tag);
    const auto expected_version = parsed_version ? ToString(*parsed_version) : std::string{};
    const auto channel_name = ChannelName(channel);
    if (!UpdateManifest::ValidateManifestForRelease(*manifest, UpdateManifest::ProductId,
                                                    Common::g_build_release_platform, selected->tag,
                                                    expected_version, channel_name, asset.filename,
                                                    asset.size ? asset.size : manifest->asset.size,
                                                    asset.sha256.empty() ? manifest->asset.sha256_hex : asset.sha256,
                                                    verr)) {
        // If GitHub API didn't publish sha256/size, require manifest to be internally consistent and still bind name/tag.
        if (asset.sha256.empty() || asset.size == 0) {
            if (!UpdateManifest::ValidateManifestForRelease(*manifest, UpdateManifest::ProductId,
                                                            Common::g_build_release_platform, selected->tag,
                                                            expected_version, channel_name, asset.filename,
                                                            manifest->asset.size, manifest->asset.sha256_hex, verr)) {
                return {.failure = MapVerifyError(verr), .message = "Manifest does not match release"};
            }
        } else {
            return {.failure = MapVerifyError(verr), .message = "Manifest does not match release asset"};
        }
    }

    VerifiedUpdate vu;
    vu.release = *selected;
    vu.asset = asset;
    vu.manifest = *manifest;
    vu.manifest_bytes = *manifest_bytes;
    vu.manifest_signature = *manifest_sig;
    vu.trust_store_bytes = std::move(verified_ts_bytes);
    vu.trust_store_signature = std::move(verified_ts_sig);
    LOG_INFO(Frontend, "Verified update {} ({})", selected->title, manifest->asset.sha256_hex);
    return {.update = *selected, .verified = std::move(vu)};
}

CheckResult Check(UpdateChannel channel) {
    // Production: fail closed if no embedded root. Dev/test callers should use CheckWithTrust.
    if (!UpdateTrust::ProductionTrustProvisioned()) {
        return {.failure = Failure::NotProvisioned,
                .message = "Production update trust is not provisioned"};
    }
    return CheckWithTrust(channel, {}, {}, 0);
}

std::optional<Common::Net::Release> GetUpdate(UpdateChannel channel) {
    return Check(channel).update;
}

} // namespace UpdateChecker
