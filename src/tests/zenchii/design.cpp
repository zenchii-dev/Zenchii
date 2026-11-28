// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include <QColor>
#include <QFile>
#include <QPalette>
#include <QString>

#include "zenchii/design/theme.h"
#include "zenchii/design/tokens.h"

TEST_CASE("Zenchii design tokens define the product identity", "[zenchii][design]") {
    using namespace Zenchii::Design;

    CHECK(Brand::name == "ZENCHII");
    CHECK(Brand::tagline == "PLAY BEYOND LIMITS");
    CHECK(Brand::theme_key == "zenchii");
    CHECK(Color::background == "#0B0A12");
    CHECK(Color::control_border == "#4A4C54");
    CHECK(Color::primary == "#8B5CF6");
    CHECK(Color::secondary == "#22D3EE");
    CHECK(Color::surface != Color::background);
    CHECK(Color::text != Color::text_secondary);
    CHECK(Motion::fast_ms < Motion::normal_ms);
    CHECK(Motion::normal_ms < Motion::slow_ms);
}

TEST_CASE("Zenchii palette uses semantic tokens", "[zenchii][design]") {
    const QPalette palette = Zenchii::Design::Palette();

    CHECK(palette.color(QPalette::Window) == QColor(QStringLiteral("#0B0A12")));
    CHECK(palette.color(QPalette::Base) == QColor(QStringLiteral("#13111D")));
    CHECK(palette.color(QPalette::Button) == QColor(QStringLiteral("#1B1828")));
    CHECK(palette.color(QPalette::Highlight) == QColor(QStringLiteral("#8B5CF6")));
    CHECK(palette.color(QPalette::Link) == QColor(QStringLiteral("#22D3EE")));
    CHECK(palette.color(QPalette::Text) == QColor(QStringLiteral("#F2F0FA")));
    CHECK(palette.color(QPalette::Disabled, QPalette::Text) ==
          QColor(QStringLiteral("#6A6678")));
}

TEST_CASE("Zenchii stylesheet is token-generated and complete", "[zenchii][design]") {
    const QString css = Zenchii::Design::StyleSheet();

    CHECK(!css.isEmpty());
    CHECK(css.contains(QStringLiteral("#8B5CF6")));
    CHECK(css.contains(QStringLiteral("#22D3EE")));
    CHECK(css.contains(QStringLiteral("QMenuBar")));
    CHECK(css.contains(QStringLiteral("QTabBar")));
    CHECK(css.contains(QStringLiteral("QScrollBar")));
    CHECK(css.contains(QStringLiteral("zenchiiVariant")));
    CHECK(!css.contains(QStringLiteral("{{")));
    // The inherited Lichii pink must not leak into the branded theme.
    CHECK(!css.contains(QStringLiteral("f0386b"), Qt::CaseInsensitive));
    CHECK(!css.contains(QStringLiteral(":/lichii/icons/check_")));
    CHECK(!css.contains(QStringLiteral(":/lichii/icons/radio_")));
}

TEST_CASE("Zenchii brand resources are compiled into the library", "[zenchii][design]") {
    using Zenchii::Design::HasBrandResources;

    REQUIRE(HasBrandResources());
    CHECK(QFile::exists(QStringLiteral(":/zenchii/brand/zenchii-mark.svg")));
    CHECK(QFile::exists(QStringLiteral(":/zenchii/brand/zenchii-logo-horizontal.svg")));
    CHECK(QFile::exists(QStringLiteral(":/zenchii/brand/zenchii-mark-mono.svg")));
    CHECK(QFile::exists(QStringLiteral(":/zenchii/brand/zenchii-wordmark@2x.png")));
}
