// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

class QApplication;
class QPalette;

namespace Zenchii::Design {

/// Builds the application-wide palette from the centralized design tokens.
[[nodiscard]] QPalette Palette();

/// Builds the application-wide stylesheet from the centralized design tokens.
[[nodiscard]] QString StyleSheet();

/// Applies the Zenchii palette and stylesheet to an existing QApplication.
void Apply(QApplication& app);

/// True when the compiled-in Zenchii brand resources are available.
[[nodiscard]] bool HasBrandResources();

} // namespace Zenchii::Design
