// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend_common/update/semver.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <ranges>

#include <fmt/format.h>

namespace UpdateChecker {

namespace {

bool IsAsciiDigit(char c) {
    return c >= '0' && c <= '9';
}

bool IsAlphaNumHyphen(char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-';
}

std::optional<u64> ParseNumeric(std::string_view s) {
    if (s.empty()) {
        return std::nullopt;
    }
    if (s.size() > 1 && s.front() == '0') {
        return std::nullopt;
    }
    for (char c : s) {
        if (!IsAsciiDigit(c)) {
            return std::nullopt;
        }
    }
    u64 value{};
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (ec != std::errc{} || ptr != s.data() + s.size()) {
        return std::nullopt;
    }
    return value;
}

std::vector<std::string> SplitDots(std::string_view s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        const size_t dot = s.find('.', start);
        const size_t end = dot == std::string_view::npos ? s.size() : dot;
        out.emplace_back(s.substr(start, end - start));
        if (dot == std::string_view::npos) {
            break;
        }
        start = dot + 1;
    }
    return out;
}

bool IsNumericIdentifier(std::string_view s) {
    return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; });
}

} // namespace

std::optional<SemVer> ParseSemVer(std::string_view text) {
    if (text.starts_with('v') || text.starts_with('V')) {
        text.remove_prefix(1);
    }
    if (text.empty()) {
        return std::nullopt;
    }

    const size_t build_pos = text.find('+');
    std::string build;
    std::string_view core_pre = text;
    if (build_pos != std::string_view::npos) {
        build = std::string(text.substr(build_pos + 1));
        core_pre = text.substr(0, build_pos);
        if (build.empty()) {
            return std::nullopt;
        }
        for (char c : build) {
            if (!IsAlphaNumHyphen(c) && c != '.') {
                return std::nullopt;
            }
        }
        if (build.front() == '.' || build.back() == '.' || build.find("..") != std::string::npos) {
            return std::nullopt;
        }
    }

    const size_t pre_pos = core_pre.find('-');
    std::string_view core = core_pre;
    std::vector<std::string> prerelease;
    if (pre_pos != std::string_view::npos) {
        const std::string_view pre = core_pre.substr(pre_pos + 1);
        core = core_pre.substr(0, pre_pos);
        if (pre.empty()) {
            return std::nullopt;
        }
        prerelease = SplitDots(pre);
        for (const auto& id : prerelease) {
            if (id.empty()) {
                return std::nullopt;
            }
            for (char c : id) {
                if (!IsAlphaNumHyphen(c)) {
                    return std::nullopt;
                }
            }
            if (IsNumericIdentifier(id) && id.size() > 1 && id.front() == '0') {
                return std::nullopt;
            }
        }
    }

    const auto parts = SplitDots(core);
    if (parts.size() != 3) {
        return std::nullopt;
    }
    const auto major = ParseNumeric(parts[0]);
    const auto minor = ParseNumeric(parts[1]);
    const auto patch = ParseNumeric(parts[2]);
    if (!major || !minor || !patch) {
        return std::nullopt;
    }

    return SemVer{*major, *minor, *patch, std::move(prerelease), std::move(build)};
}

std::string ToString(const SemVer& v) {
    std::string out = fmt::format("{}.{}.{}", v.major, v.minor, v.patch);
    if (!v.prerelease.empty()) {
        out += '-';
        for (size_t i = 0; i < v.prerelease.size(); ++i) {
            if (i != 0) out += '.';
            out += v.prerelease[i];
        }
    }
    if (!v.build.empty()) {
        out += '+';
        out += v.build;
    }
    return out;
}

int CompareSemVer(const SemVer& a, const SemVer& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    if (a.prerelease.empty() && b.prerelease.empty()) return 0;
    if (a.prerelease.empty()) return 1; // release > prerelease
    if (b.prerelease.empty()) return -1;

    const size_t n = std::min(a.prerelease.size(), b.prerelease.size());
    for (size_t i = 0; i < n; ++i) {
        const auto& ai = a.prerelease[i];
        const auto& bi = b.prerelease[i];
        const bool a_num = IsNumericIdentifier(ai);
        const bool b_num = IsNumericIdentifier(bi);
        if (a_num && b_num) {
            const u64 av = *ParseNumeric(ai);
            const u64 bv = *ParseNumeric(bi);
            if (av != bv) return av < bv ? -1 : 1;
        } else if (a_num != b_num) {
            return a_num ? -1 : 1; // numeric < alpha
        } else {
            if (ai != bi) return ai < bi ? -1 : 1;
        }
    }
    if (a.prerelease.size() != b.prerelease.size()) {
        return a.prerelease.size() < b.prerelease.size() ? -1 : 1;
    }
    return 0;
}

bool IsValidSemVer(std::string_view text) {
    return ParseSemVer(text).has_value();
}

std::string_view ChannelName(UpdateChannel channel) {
    switch (channel) {
    case UpdateChannel::Stable:
        return "stable";
    case UpdateChannel::EarlyAccess:
        return "early-access";
    }
    return "stable";
}

std::optional<UpdateChannel> ParseChannel(std::string_view name) {
    if (name == "stable") return UpdateChannel::Stable;
    if (name == "early-access" || name == "early_access" || name == "prerelease") {
        return UpdateChannel::EarlyAccess;
    }
    return std::nullopt;
}

} // namespace UpdateChecker
