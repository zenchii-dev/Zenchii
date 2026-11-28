// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "common/net/net.h"
#include "frontend_common/update/manifest.h"
#include "frontend_common/update/semver.h"

namespace UpdateChecker {

enum class Failure {
    None,
    RateLimited,
    Http,
    Network,
    NotReleaseBuild,
    InvalidConfig,
    NotProvisioned,
    ManifestMissing,
    ManifestInvalid,
    SignatureInvalid,
    TrustStoreInvalid,
    ReplayDetected,
    AssetMismatch,
};

struct VerifiedUpdate {
    Common::Net::Release release;
    Common::Net::Asset asset;
    UpdateManifest::UpdateManifest manifest;
    std::vector<u8> manifest_bytes;     // exact signed bytes
    std::vector<u8> manifest_signature; // detached Ed25519 signature
    std::vector<u8> trust_store_bytes;
    std::vector<u8> trust_store_signature;
};

struct CheckResult {
    // Selected release for UI compatibility. Present only when manifest verification passed.
    std::optional<Common::Net::Release> update;
    std::optional<VerifiedUpdate> verified;
    Failure failure{Failure::None};
    int status{};
    std::string message;
};

Failure ClassifyFailure(int status);
bool IsReleaseBuild(std::string_view build_tag, std::string_view platform);

CheckResult Check(UpdateChannel channel = UpdateChannel::EarlyAccess);
std::optional<Common::Net::Release> GetUpdate(UpdateChannel channel = UpdateChannel::EarlyAccess);

std::optional<Common::Net::Release> SelectUpdate(
    std::span<const Common::Net::Release> releases, std::string_view build_tag,
    std::string_view platform, UpdateChannel channel,
    Common::Net::LinuxPackage package = Common::Net::LinuxPackage::Any);

// Legacy build-N selector retained for compatibility with existing tests/callers.
std::optional<Common::Net::Release> SelectUpdate(
    std::span<const Common::Net::Release> releases, std::string_view build_tag,
    std::string_view platform, Common::Net::LinuxPackage package = Common::Net::LinuxPackage::Any);

// Test/dev hook: verify using an explicit trust store bytes+sig and optional cached version.
// Production path should use embedded root and fail closed when not provisioned.
CheckResult CheckWithTrust(UpdateChannel channel, std::span<const u8> trust_store_bytes,
                           std::span<const u8> trust_store_sig, u64 cached_trust_version = 0);

#if defined(ZENCHII_TEST_UPDATE_TRUST)
// Test-only override so a fixture can simulate an older installed build without rebuilding the
// generated SCM constants. Never compiled into production Zenchii/updater targets.
namespace Test {
void SetBuildTag(std::string tag);
void ClearBuildTag();
} // namespace Test
#endif

} // namespace UpdateChecker
