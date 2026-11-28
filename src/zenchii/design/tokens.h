// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string_view>

namespace Zenchii::Design {

// Single source of truth for the Zenchii visual language.
// Values here are consumed by Theme::Palette(), Theme::StyleSheet() and the design tests.
namespace Brand {
inline constexpr std::string_view name = "ZENCHII";
inline constexpr std::string_view tagline = "PLAY BEYOND LIMITS";
inline constexpr std::string_view theme_key = "zenchii";
inline constexpr std::string_view version = "0.1.0";
inline constexpr std::string_view edition = "Early Access";
inline constexpr std::string_view title = "Zenchii 0.1.0";
} // namespace Brand

namespace Color {
inline constexpr std::string_view background = "#0B0A12";
inline constexpr std::string_view surface = "#13111D";
inline constexpr std::string_view surface_elevated = "#1B1828";
inline constexpr std::string_view surface_hover = "#241F36";
inline constexpr std::string_view surface_pressed = "#2C2542";
inline constexpr std::string_view surface_sunken = "#0F0D18";

inline constexpr std::string_view primary = "#8B5CF6";
inline constexpr std::string_view primary_hover = "#A78BFA";
inline constexpr std::string_view primary_pressed = "#7C3AED";
inline constexpr std::string_view primary_soft = "rgba(139, 92, 246, 0.16)";
inline constexpr std::string_view primary_focus = "rgba(139, 92, 246, 0.55)";

inline constexpr std::string_view secondary = "#22D3EE";
inline constexpr std::string_view secondary_soft = "rgba(34, 211, 238, 0.12)";

inline constexpr std::string_view text = "#F2F0FA";
inline constexpr std::string_view text_secondary = "#CBC7DB";
inline constexpr std::string_view text_muted = "#9691AB";
inline constexpr std::string_view text_disabled = "#6A6678";
inline constexpr std::string_view text_inverted = "#0B0A12";
inline constexpr std::string_view text_on_brand = "#FFFFFF";

inline constexpr std::string_view border = "#332D49";
inline constexpr std::string_view border_subtle = "#241F36";
inline constexpr std::string_view border_focus = primary;
inline constexpr std::string_view control_border = "#4A4C54";
inline constexpr std::string_view shadow = "#05040A";

inline constexpr std::string_view success = "#34D399";
inline constexpr std::string_view warning = "#FBBF24";
inline constexpr std::string_view error = "#FB7185";
inline constexpr std::string_view info = secondary;
} // namespace Color

namespace Typography {
// Segoe UI covers Latin and Arabic on Windows; YaHei UI is a safe CJK fallback.
inline constexpr std::string_view family = "\"Segoe UI\", \"Microsoft YaHei UI\", sans-serif";
inline constexpr std::string_view mono_family = "\"Cascadia Mono\", Consolas, monospace";
inline constexpr int ui_point_size = 9;
inline constexpr int small_point_size = 8;
inline constexpr int title_point_size = 16;
inline constexpr int page_title_point_size = 20;
} // namespace Typography

namespace Space {
inline constexpr int xxs = 2;
inline constexpr int xs = 4;
inline constexpr int sm = 8;
inline constexpr int md = 12;
inline constexpr int lg = 16;
inline constexpr int xl = 24;
inline constexpr int page_margin = 24;
inline constexpr int widget_gap = 8;
inline constexpr int control_height = 30;
} // namespace Space

namespace Radius {
inline constexpr int sm = 4;
inline constexpr int md = 6;
inline constexpr int lg = 10;
} // namespace Radius

namespace Border {
inline constexpr int width = 1;
} // namespace Border

namespace Elevation {
// Qt stylesheets do not support box-shadow; depth is expressed through surface
// steps plus these border/shadow tokens. The shadow token is used by the palette.
inline constexpr std::string_view surface_step = Color::surface_elevated;
} // namespace Elevation

namespace Motion {
// Durations in milliseconds, for restrained QPropertyAnimation usage by future
// Zenchii widgets. QSS itself cannot animate property changes in Qt 6.
inline constexpr int fast_ms = 90;
inline constexpr int normal_ms = 140;
inline constexpr int slow_ms = 220;
} // namespace Motion

} // namespace Zenchii::Design
