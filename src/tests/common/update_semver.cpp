// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include "frontend_common/update/semver.h"

using UpdateChecker::CompareSemVer;
using UpdateChecker::ParseSemVer;
using UpdateChecker::SemVer;
using UpdateChecker::UpdateChannel;

TEST_CASE("SemVer parses and compares", "[update][semver]") {
    auto a = ParseSemVer("0.9.0");
    auto b = ParseSemVer("0.10.0");
    REQUIRE(a);
    REQUIRE(b);
    CHECK(CompareSemVer(*a, *b) < 0);

    auto c = ParseSemVer("v0.2.0");
    auto d = ParseSemVer("0.1.9");
    REQUIRE(c);
    REQUIRE(d);
    CHECK(CompareSemVer(*c, *d) > 0);
}

TEST_CASE("SemVer prerelease precedence", "[update][semver]") {
    auto r = ParseSemVer("1.0.0");
    auto pre = ParseSemVer("1.0.0-alpha.1");
    auto pre2 = ParseSemVer("1.0.0-alpha.2");
    auto beta = ParseSemVer("1.0.0-beta.1");
    auto num = ParseSemVer("1.0.0-1");
    auto num2 = ParseSemVer("1.0.0-2");
    REQUIRE(r); REQUIRE(pre); REQUIRE(pre2); REQUIRE(beta); REQUIRE(num); REQUIRE(num2);
    CHECK(CompareSemVer(*pre, *r) < 0);
    CHECK(CompareSemVer(*pre, *pre2) < 0);
    CHECK(CompareSemVer(*pre2, *beta) < 0);
    CHECK(CompareSemVer(*num, *num2) < 0);
    CHECK(CompareSemVer(*num, *pre) < 0); // numeric < alpha
}

TEST_CASE("SemVer build metadata ignored and invalid rejected", "[update][semver]") {
    auto a = ParseSemVer("1.2.3+build.1");
    auto b = ParseSemVer("1.2.3+build.2");
    REQUIRE(a); REQUIRE(b);
    CHECK(CompareSemVer(*a, *b) == 0);

    CHECK_FALSE(ParseSemVer("01.2.3"));
    CHECK_FALSE(ParseSemVer("1.2"));
    CHECK_FALSE(ParseSemVer("1.2.3-"));
    CHECK_FALSE(ParseSemVer("1.2.3+"));
    CHECK_FALSE(ParseSemVer("1.2.3-alpha..1"));
    CHECK_FALSE(ParseSemVer("foo"));
}

TEST_CASE("Update channel parsing", "[update][semver]") {
    CHECK(UpdateChecker::ParseChannel("stable") == UpdateChannel::Stable);
    CHECK(UpdateChecker::ParseChannel("early-access") == UpdateChannel::EarlyAccess);
    CHECK_FALSE(UpdateChecker::ParseChannel("nightly"));
}
