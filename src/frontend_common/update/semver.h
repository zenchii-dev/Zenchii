// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"

namespace UpdateChecker {

struct SemVer {
    u64 major{};
    u64 minor{};
    u64 patch{};
    std::vector<std::string> prerelease;
    std::string build;

    [[nodiscard]] bool IsPrerelease() const { return !prerelease.empty(); }
};

[[nodiscard]] std::optional<SemVer> ParseSemVer(std::string_view text);
[[nodiscard]] std::string ToString(const SemVer& v);
// -1 if a<b, 0 if equal, 1 if a>b. Build metadata ignored per SemVer 2.0.0.
[[nodiscard]] int CompareSemVer(const SemVer& a, const SemVer& b);
[[nodiscard]] bool IsValidSemVer(std::string_view text);

enum class UpdateChannel {
    Stable,
    EarlyAccess,
};

[[nodiscard]] std::string_view ChannelName(UpdateChannel channel);
[[nodiscard]] std::optional<UpdateChannel> ParseChannel(std::string_view name);

} // namespace UpdateChecker
