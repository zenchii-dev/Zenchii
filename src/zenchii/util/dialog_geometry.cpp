// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "zenchii/util/dialog_geometry.h"

#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QGuiApplication>
#include <QLabel>
#include <QMessageBox>
#include <QMetaObject>
#include <QScreen>
#include <QWindow>

namespace Zenchii::Util {
namespace {

constexpr int screen_margin = 8;

bool IsFullSurfaceDialog(const QDialog* dialog) {
    const QString name = dialog->objectName();
    return name == QStringLiteral("OverlayDialog") ||
           name == QStringLiteral("QtSoftwareKeyboardDialog");
}

QScreen* ScreenFor(const QWidget* widget) {
    if (widget == nullptr) {
        return QGuiApplication::primaryScreen();
    }

    if (const QWindow* window = widget->windowHandle(); window != nullptr &&
                                                       window->screen() != nullptr) {
        return window->screen();
    }

    if (const QWidget* parent = widget->parentWidget(); parent != nullptr) {
        if (const QWindow* parent_window = parent->windowHandle();
            parent_window != nullptr && parent_window->screen() != nullptr) {
            return parent_window->screen();
        }
    }

    const QWidget* top = widget->window();
    const QPoint point = top != nullptr ? top->frameGeometry().center() : widget->geometry().center();
    if (QScreen* screen = QGuiApplication::screenAt(point); screen != nullptr) {
        return screen;
    }
    return QGuiApplication::primaryScreen();
}

QRect UsableGeometry(const QWidget* widget) {
    QScreen* screen = ScreenFor(widget);
    if (screen == nullptr) {
        return {};
    }
    // availableGeometry() excludes the taskbar and other reserved desktop areas. The small inset
    // leaves room for the window frame and keeps the dialog off the monitor edge on Windows.
    return screen->availableGeometry().adjusted(screen_margin, screen_margin, -screen_margin,
                                                -screen_margin);
}

void EnableTextWrapping(QWidget* dialog) {
    auto* const box = qobject_cast<QMessageBox*>(dialog);
    if (box == nullptr) {
        return;
    }
    for (QLabel* label : box->findChildren<QLabel*>()) {
        label->setWordWrap(true);
        label->setSizePolicy(label->sizePolicy().horizontalPolicy(), QSizePolicy::Preferred);
    }
}

} // namespace

QRect FitGeometryToScreen(QRect geometry, const QRect& available, const QSize& minimum) {
    if (available.isEmpty()) {
        return geometry;
    }

    QSize size = geometry.size();
    if (size.isEmpty()) {
        size = minimum;
    }
    size = size.expandedTo(minimum.isEmpty() ? QSize{0, 0} : minimum);
    size.setWidth(qMin(size.width(), available.width()));
    size.setHeight(qMin(size.height(), available.height()));

    const int x = qBound(available.left(), geometry.x(), available.right() + 1 - size.width());
    const int y = qBound(available.top(), geometry.y(), available.bottom() + 1 - size.height());
    return {x, y, size.width(), size.height()};
}

void CenterDialogOnScreen(QWidget* dialog) {
    if (dialog == nullptr || !dialog->isWindow()) {
        return;
    }

    EnableTextWrapping(dialog);
    const QRect available = UsableGeometry(dialog);
    if (available.isEmpty()) {
        return;
    }

    QSize size = dialog->sizeHint().expandedTo(dialog->minimumSizeHint());
    if (size.isEmpty()) {
        size = dialog->size();
    }
    QRect rect{QPoint{0, 0}, size};
    rect.moveCenter(available.center());
    dialog->setGeometry(FitGeometryToScreen(rect, available, dialog->minimumSizeHint()));
}

void EnsureDialogOnScreen(QWidget* dialog) {
    if (dialog == nullptr || !dialog->isWindow()) {
        return;
    }

    EnableTextWrapping(dialog);
    const QRect available = UsableGeometry(dialog);
    if (available.isEmpty()) {
        return;
    }

    const QRect frame = dialog->frameGeometry();
    const QRect client = dialog->geometry();
    const QRect fitted = FitGeometryToScreen(frame, available, dialog->minimumSizeHint());
    const QPoint frame_origin = client.topLeft() - frame.topLeft();
    const QSize client_size{qMax(0, client.width() - (frame.width() - fitted.width())),
                            qMax(0, client.height() - (frame.height() - fitted.height()))};
    const QRect result{fitted.topLeft() + frame_origin, client_size};
    if (result != client) {
        dialog->setGeometry(result);
    }
}

DialogGeometryWatcher::DialogGeometryWatcher(QObject* parent) : QObject{parent} {}

bool DialogGeometryWatcher::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Show) {
        if (auto* const dialog = qobject_cast<QDialog*>(watched);
            dialog != nullptr && dialog->isWindow() && !IsFullSurfaceDialog(dialog)) {
            // Qt centers a freshly shown dialog after the Show event is delivered. Defer the
            // clamp so the final geometry is the one checked against the usable screen area.
            // Raise/activate as well: the confirmation dialog can be opened while a frameless
            // fullscreen render window is the active native window.
            QMetaObject::invokeMethod(dialog,
                                      [dialog] {
                                          EnsureDialogOnScreen(dialog);
                                          dialog->raise();
                                          dialog->activateWindow();
                                      },
                                      Qt::QueuedConnection);
        }
    }
    return QObject::eventFilter(watched, event);
}

} // namespace Zenchii::Util
