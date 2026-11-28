// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QRect>
#include <QSize>

class QDialog;
class QEvent;
class QWidget;

namespace Zenchii::Util {

/// Clamps a dialog rectangle to the usable part of a screen. The minimum size is honoured unless
/// the available area itself is smaller. The returned rectangle never extends past `available`.
[[nodiscard]] QRect FitGeometryToScreen(QRect geometry, const QRect& available,
                                        const QSize& minimum = QSize{});

/// Centers a dialog over its parent (or the usable screen area) and makes sure it fits there.
/// Used for message boxes that are created without an explicit geometry.
void CenterDialogOnScreen(QWidget* dialog);

/// Keeps an already positioned dialog inside the usable area of the screen it belongs to.
/// Dialogs that are already fully visible are left untouched, so bespoke placements survive.
void EnsureDialogOnScreen(QWidget* dialog);

/// Application-wide watcher that applies EnsureDialogOnScreen() after a dialog is shown.
/// Overlay/keyboard dialogs are intentionally full-surface and are skipped.
class DialogGeometryWatcher final : public QObject {
    Q_OBJECT

public:
    explicit DialogGeometryWatcher(QObject* parent = nullptr);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
};

} // namespace Zenchii::Util
