// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPoint>
#include <QPushButton>
#include <QRect>
#include <QScreen>
#include <QTest>
#include <QVBoxLayout>
#include <QWidget>

#include "zenchii/product/product_shell.h"
#include "zenchii/util/dialog_geometry.h"

namespace {

QRect CurrentUsableGeometry() {
    QScreen* const screen = QGuiApplication::primaryScreen();
    if (screen == nullptr) {
        return {};
    }
    // Match the small frame inset applied by the production helper.
    return screen->availableGeometry().adjusted(8, 8, -8, -8);
}

QString RectToString(const QRect& rect) {
    return QStringLiteral("x=%1 y=%2 w=%3 h=%4")
        .arg(rect.x())
        .arg(rect.y())
        .arg(rect.width())
        .arg(rect.height());
}

} // namespace

class UiVisibilityTest final : public QObject {
    Q_OBJECT

private slots:
    void immersiveModeHidesSidebarAndExpandsSession();
    void immersiveModeRestoresChromeAcrossRepeatedTransitions();
    void immersiveModeSurvivesSessionViewChanges();
    void fitGeometryClampsToSmallWorkArea();
    void fitGeometryClampsToSecondaryMonitorWorkArea();
    void fitGeometryHonoursMinimumWhenItFits();
    void fitGeometryRespectsTaskbarReducedWorkArea();
    void fitGeometryFitsScaledLogicalWorkAreas();
    void messageBoxWrapsAndFitsUsableScreen();
    void messageBoxParentedToFullscreenRenderWindowKeepsButtonsVisible();
    void dialogWatcherClampsOffScreenDialogAndKeepsButtonsVisible();
};

void UiVisibilityTest::immersiveModeHidesSidebarAndExpandsSession() {
    QWidget host;
    host.resize(1000, 600);
    auto* const shell = new Zenchii::Product::ProductShell(&host);
    auto* const layout = new QHBoxLayout(&host);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(shell);

    auto* const navigation = shell->findChild<QListWidget*>(
        QStringLiteral("ZenchiiNavigationRail"));
    auto* const status = shell->findChild<QLabel*>(QStringLiteral("ZenchiiStatusLabel"));
    QVERIFY(navigation != nullptr);
    QVERIFY(status != nullptr);

    host.show();
    QVERIFY(host.isVisible());
    QApplication::processEvents();

    QWidget* const session = shell->SessionHost();
    QVERIFY(session != nullptr);
    QVERIFY(navigation->isVisible());
    const int normal_session_width = session->width();
    QVERIFY2(normal_session_width > 0 && normal_session_width < shell->width(),
             qPrintable(QStringLiteral("normal=%1 shell=%2")
                            .arg(normal_session_width)
                            .arg(shell->width())));
    shell->SetStatusMessage(QStringLiteral("Ready"));
    QVERIFY(status->isVisible());

    shell->SetImmersiveMode(true);
    QApplication::processEvents();

    QVERIFY(shell->IsImmersiveMode());
    QVERIFY(!navigation->isVisible());
    QVERIFY(!status->isVisible());
    QVERIFY(session->isVisible());
    QVERIFY2(session->width() > normal_session_width,
             qPrintable(QStringLiteral("normal=%1 immersive=%2")
                            .arg(normal_session_width)
                            .arg(session->width())));
    QCOMPARE(session->width(), shell->width());

    // Status updates made while immersive must not reintroduce application chrome.
    shell->SetStatusMessage(QStringLiteral("Still rendering"));
    QVERIFY(!status->isVisible());

    shell->SetImmersiveMode(false);
    QApplication::processEvents();

    QVERIFY(!shell->IsImmersiveMode());
    QVERIFY(navigation->isVisible());
    QVERIFY(status->isVisible());
    QCOMPARE(session->width(), normal_session_width);
}

void UiVisibilityTest::immersiveModeRestoresChromeAcrossRepeatedTransitions() {
    QWidget host;
    host.resize(1280, 720);
    auto* const shell = new Zenchii::Product::ProductShell(&host);
    auto* const layout = new QHBoxLayout(&host);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(shell);
    auto* const navigation = shell->findChild<QListWidget*>(
        QStringLiteral("ZenchiiNavigationRail"));
    QVERIFY(navigation != nullptr);

    host.show();
    QVERIFY(host.isVisible());
    QApplication::processEvents();

    QWidget* const session = shell->SessionHost();
    const int normal_session_width = session->width();

    for (int iteration = 0; iteration < 4; ++iteration) {
        shell->SetImmersiveMode(true);
        QApplication::processEvents();
        QVERIFY(shell->IsImmersiveMode());
        QVERIFY(!navigation->isVisible());
        QCOMPARE(session->width(), shell->width());

        shell->SetImmersiveMode(false);
        QApplication::processEvents();
        QVERIFY(!shell->IsImmersiveMode());
        QVERIFY(navigation->isVisible());
        QCOMPARE(session->width(), normal_session_width);
    }
}

void UiVisibilityTest::immersiveModeSurvivesSessionViewChanges() {
    QWidget host;
    host.resize(1280, 720);
    auto* const shell = new Zenchii::Product::ProductShell(&host);
    auto* const layout = new QHBoxLayout(&host);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(shell);
    auto* const navigation = shell->findChild<QListWidget*>(
        QStringLiteral("ZenchiiNavigationRail"));
    QVERIFY(navigation != nullptr);

    auto* const page = new QWidget(shell);
    QCOMPARE(shell->AddPage(QStringLiteral("library"), QStringLiteral("Library"), QIcon(), page), 1);

    host.show();
    QVERIFY(host.isVisible());
    QApplication::processEvents();
    QVERIFY(navigation->isVisible());

    shell->SetImmersiveMode(true);
    QApplication::processEvents();
    QVERIFY(!navigation->isVisible());

    // Boot/stop and window-mode changes can switch the shell view while fullscreen is active.
    shell->ShowSessionView();
    QApplication::processEvents();
    QVERIFY(!navigation->isVisible());

    shell->ShowProductView();
    QApplication::processEvents();
    QVERIFY(!navigation->isVisible());
    QCOMPARE(shell->CurrentPage(), QStringLiteral("library"));

    shell->SetImmersiveMode(false);
    QApplication::processEvents();
    QVERIFY(navigation->isVisible());
}

void UiVisibilityTest::fitGeometryClampsToSmallWorkArea() {
    const QRect available{0, 0, 1280, 720};
    const QRect result = Zenchii::Util::FitGeometryToScreen(
        QRect{-120, -80, 1600, 900}, available, QSize{520, 300});

    QVERIFY2(available.contains(result), qPrintable(RectToString(result)));
    QCOMPARE(result, QRect(0, 0, 1280, 720));
}

void UiVisibilityTest::fitGeometryClampsToSecondaryMonitorWorkArea() {
    // A monitor to the left of the primary monitor has negative coordinates on Windows.
    const QRect available{-1920, 120, 1366, 768};
    const QRect result = Zenchii::Util::FitGeometryToScreen(
        QRect{-1980, 80, 1600, 900}, available, QSize{400, 260});

    QVERIFY2(available.contains(result), qPrintable(RectToString(result)));
    QCOMPARE(result, QRect(-1920, 120, 1366, 768));
}

void UiVisibilityTest::fitGeometryHonoursMinimumWhenItFits() {
    const QRect available{100, 50, 1920, 1080};
    const QRect result = Zenchii::Util::FitGeometryToScreen(
        QRect{1800, 900, 300, 200}, available, QSize{520, 320});

    QVERIFY2(available.contains(result), qPrintable(RectToString(result)));
    QCOMPARE(result.size(), QSize(520, 320));
    QCOMPARE(result.right(), available.right());
    QCOMPARE(result.bottom(), available.bottom());
}

void UiVisibilityTest::fitGeometryRespectsTaskbarReducedWorkArea() {
    // 1920x1080 physical screen with a 40px taskbar: only 1040px are usable.
    const QRect available{0, 0, 1920, 1040};
    const QRect result = Zenchii::Util::FitGeometryToScreen(
        QRect{1700, 1000, 400, 300}, available, QSize{320, 240});

    QVERIFY2(available.contains(result), qPrintable(RectToString(result)));
    QCOMPARE(result.right(), available.right());
    QCOMPARE(result.bottom(), available.bottom());
}

void UiVisibilityTest::fitGeometryFitsScaledLogicalWorkAreas() {
    struct Case {
        int percent;
        QRect available;
    };
    // Qt geometry is in logical pixels; these are the work areas seen at common Windows scales.
    const Case cases[] = {
        {100, QRect{0, 0, 1280, 720}},
        {125, QRect{0, 0, 1024, 576}},
        {150, QRect{0, 0, 853, 480}},
        {200, QRect{0, 0, 640, 360}},
    };

    for (const Case& test_case : cases) {
        const QRect geometry{test_case.available.right() - 100,
                             test_case.available.bottom() - 100, 600, 400};
        const QRect result = Zenchii::Util::FitGeometryToScreen(
            geometry, test_case.available, QSize{320, 240});
        QVERIFY2(test_case.available.contains(result),
                 qPrintable(QStringLiteral("%1%: %2")
                                .arg(test_case.percent)
                                .arg(RectToString(result))));
    }
}

void UiVisibilityTest::messageBoxWrapsAndFitsUsableScreen() {
    const QRect available = CurrentUsableGeometry();
    QVERIFY2(!available.isEmpty(), qPrintable(RectToString(available)));

    QMessageBox box;
    box.setWindowTitle(QStringLiteral("Stop emulation"));
    box.setText(QStringLiteral(
        "Are you sure you want to stop the emulation? Any unsaved progress will be lost. "
        "This confirmation must remain readable and its buttons must stay visible even when "
        "the application is fullscreen on a small or high-DPI display."));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    Zenchii::Util::CenterDialogOnScreen(&box);
    box.show();
    QTest::qWait(20);
    // QMessageBox can resize itself in showEvent(); fit it again after its final layout pass.
    Zenchii::Util::CenterDialogOnScreen(&box);

    const auto labels = box.findChildren<QLabel*>();
    QVERIFY(!labels.isEmpty());
    for (QLabel* const label : labels) {
        QVERIFY(label->wordWrap());
    }

    const QRect frame = box.frameGeometry();
    QVERIFY2(available.contains(frame), qPrintable(RectToString(frame)));

    const auto buttons = box.findChildren<QPushButton*>();
    QVERIFY(!buttons.isEmpty());
    for (QPushButton* const button : buttons) {
        if (!button->isVisible()) {
            continue;
        }
        const QRect button_rect{button->mapToGlobal(QPoint{0, 0}), button->size()};
        QVERIFY2(available.contains(button_rect), qPrintable(RectToString(button_rect)));
    }
}

void UiVisibilityTest::messageBoxParentedToFullscreenRenderWindowKeepsButtonsVisible() {
    const QRect available = CurrentUsableGeometry();
    QVERIFY2(!available.isEmpty(), qPrintable(RectToString(available)));

    QScreen* const screen = QGuiApplication::primaryScreen();
    QVERIFY(screen != nullptr);

    Zenchii::Util::DialogGeometryWatcher watcher;
    qApp->installEventFilter(&watcher);

    // Mirror the production borderless-fullscreen path for the render surface.
    QWidget render_surface;
    render_surface.setObjectName(QStringLiteral("TestFullscreenRenderWindow"));
    render_surface.setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    const QRect screen_geometry = screen->geometry();
    render_surface.setGeometry(screen_geometry.x(), screen_geometry.y(), screen_geometry.width(),
                               screen_geometry.height() + 1);
    render_surface.show();
    render_surface.raise();
    QApplication::processEvents();

    QMessageBox box(&render_surface);
    box.setWindowTitle(QStringLiteral("Stop emulation"));
    box.setText(QStringLiteral(
        "Are you sure you want to stop the emulation? Any unsaved progress will be lost. "
        "The confirmation must stay on-screen while the game render window is fullscreen."));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    QCOMPARE(box.parentWidget(), &render_surface);

    Zenchii::Util::CenterDialogOnScreen(&box);
    box.show();
    QTest::qWait(20);
    Zenchii::Util::CenterDialogOnScreen(&box);

    QVERIFY(box.isWindow());
    const QRect frame = box.frameGeometry();
    QVERIFY2(available.contains(frame), qPrintable(RectToString(frame)));

    const auto buttons = box.findChildren<QPushButton*>();
    QVERIFY(!buttons.isEmpty());
    for (QPushButton* const button : buttons) {
        if (!button->isVisible()) {
            continue;
        }
        const QRect button_rect{button->mapToGlobal(QPoint{0, 0}), button->size()};
        QVERIFY2(available.contains(button_rect), qPrintable(RectToString(button_rect)));
    }

    qApp->removeEventFilter(&watcher);
}

void UiVisibilityTest::dialogWatcherClampsOffScreenDialogAndKeepsButtonsVisible() {
    const QRect available = CurrentUsableGeometry();
    QVERIFY2(!available.isEmpty(), qPrintable(RectToString(available)));

    Zenchii::Util::DialogGeometryWatcher watcher;
    qApp->installEventFilter(&watcher);

    QDialog dialog;
    dialog.setWindowTitle(QStringLiteral("Off-screen dialog"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);

    dialog.setGeometry(available.right() + 120, available.bottom() + 120,
                       available.width() + 400, available.height() + 400);
    dialog.show();
    QTest::qWait(20);

    qApp->removeEventFilter(&watcher);

    const QRect frame = dialog.frameGeometry();
    QVERIFY2(available.contains(frame), qPrintable(RectToString(frame)));

    const auto push_buttons = buttons->findChildren<QPushButton*>();
    QVERIFY(!push_buttons.isEmpty());
    for (QPushButton* const button : push_buttons) {
        const QRect button_rect{button->mapToGlobal(QPoint{0, 0}), button->size()};
        QVERIFY2(available.contains(button_rect), qPrintable(RectToString(button_rect)));
    }
}

QTEST_MAIN(UiVisibilityTest)
#include "ui_visibility.moc"
