// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "theme.h"

#include <QApplication>
#include <QColor>
#include <QFile>
#include <QPalette>
#include <QString>
#include <QVector>

#include "zenchii/design/tokens.h"

namespace Zenchii::Design {
namespace {

QString Token(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

QString Number(int value) {
    return QString::number(value);
}

// A qrc compiled into a static library is not automatically linked into the final
// executable, so the generated initializer must be referenced explicitly.
void InitBrandResources() {
    static const bool initialized = [] {
        Q_INIT_RESOURCE(zenchii);
        return true;
    }();
    Q_UNUSED(initialized);
}

QString Fill(QString css, const QVector<QPair<QString, QString>>& replacements) {
    for (const auto& [placeholder, value] : replacements) {
        css.replace(placeholder, value);
    }
    return css;
}

} // namespace

QPalette Palette() {
    QPalette palette;
    const QColor window(Color::background.data());
    const QColor base(Color::surface.data());
    const QColor elevated(Color::surface_elevated.data());
    const QColor text_color(Color::text.data());
    const QColor disabled(Color::text_disabled.data());
    const QColor accent(Color::primary.data());

    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::WindowText, text_color);
    palette.setColor(QPalette::Base, base);
    palette.setColor(QPalette::AlternateBase, QColor(Color::surface_sunken.data()));
    palette.setColor(QPalette::ToolTipBase, elevated);
    palette.setColor(QPalette::ToolTipText, text_color);
    palette.setColor(QPalette::PlaceholderText, QColor(Color::text_muted.data()));
    palette.setColor(QPalette::Text, text_color);
    palette.setColor(QPalette::Button, elevated);
    palette.setColor(QPalette::ButtonText, text_color);
    palette.setColor(QPalette::BrightText, QColor(Color::text_on_brand.data()));
    palette.setColor(QPalette::Light, QColor(Color::surface_hover.data()));
    palette.setColor(QPalette::Midlight, elevated);
    palette.setColor(QPalette::Mid, QColor(Color::border.data()));
    palette.setColor(QPalette::Dark, QColor(Color::surface_sunken.data()));
    palette.setColor(QPalette::Shadow, QColor(Color::shadow.data()));
    palette.setColor(QPalette::Highlight, accent);
    palette.setColor(QPalette::HighlightedText, QColor(Color::text_on_brand.data()));
    palette.setColor(QPalette::Link, QColor(Color::secondary.data()));
    palette.setColor(QPalette::LinkVisited, QColor(Color::primary_hover.data()));
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    palette.setColor(QPalette::Accent, accent);
#endif

    palette.setColor(QPalette::Disabled, QPalette::WindowText, disabled);
    palette.setColor(QPalette::Disabled, QPalette::Text, disabled);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
    palette.setColor(QPalette::Disabled, QPalette::Highlight, elevated);
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, disabled);
    return palette;
}

QString StyleSheet() {
    // The stylesheet is generated from tokens so a brand update has one source of truth.
    // Qt dynamic properties expose reusable component variants without custom widget classes.
    static const QString css = QStringLiteral(R"zenchii(
QWidget {
    font-family: {{font_family}};
    font-size: {{ui_size}}pt;
    color: {{text}};
    background-color: {{background}};
    selection-background-color: {{primary_soft_strong}};
    selection-color: {{text_on_brand}};
    border: 0;
    outline: 0;
}

QWidget:disabled { color: {{text_disabled}}; }

/* Reusable presentation variants: setProperty("zenchiiSurface", "card") etc. */
QWidget[zenchiiSurface="card"],
QFrame[zenchiiSurface="card"] {
    background-color: {{surface}};
    border: 1px solid {{border}};
    border-radius: {{radius_lg}}px;
    padding: {{space_lg}}px;
}

QWidget[zenchiiSurface="raised"],
QFrame[zenchiiSurface="raised"] {
    background-color: {{surface_elevated}};
    border: 1px solid {{border_subtle}};
    border-radius: {{radius_md}}px;
}

QLabel[zenchiiSemantic="success"] { color: {{success}}; }
QLabel[zenchiiSemantic="warning"] { color: {{warning}}; }
QLabel[zenchiiSemantic="error"] { color: {{error}}; }
QLabel[zenchiiSemantic="info"] { color: {{info}}; }
QLabel[zenchiiRole="title"] {
    font-size: {{title_size}}pt;
    font-weight: 600;
    color: {{text}};
}
QLabel[zenchiiRole="page-title"] {
    font-size: {{page_title_size}}pt;
    font-weight: 600;
    color: {{text}};
}
QLabel[zenchiiRole="metadata"] {
    font-size: {{small_size}}pt;
    color: {{text_muted}};
    font-family: {{mono_family}};
}

QLabel#ZenchiiBrandMark { padding: 0 {{space_sm}}px 0 0; background: transparent; }

QToolTip {
    color: {{text}};
    background-color: {{surface_elevated}};
    border: 1px solid {{border}};
    border-radius: {{radius_md}}px;
    padding: {{space_sm}}px {{space_md}}px;
}

QMainWindow::separator { background-color: {{border_subtle}}; width: 1px; height: 1px; }

QMenuBar {
    background-color: {{surface_sunken}};
    border-bottom: 1px solid {{border_subtle}};
    padding: {{xxs}}px {{space_sm}}px;
}

QMenuBar::item {
    background: transparent;
    color: {{text_secondary}};
    padding: {{space_sm}}px {{space_md}}px;
    border-radius: {{radius_md}}px;
}

QMenuBar::item:selected,
QMenuBar::item:pressed {
    background-color: {{surface_hover}};
    color: {{text}};
}

QMenu {
    background-color: {{surface_elevated}};
    border: 1px solid {{border}};
    border-radius: {{radius_lg}}px;
    padding: {{space_sm}}px;
}

QMenu::item {
    background: transparent;
    color: {{text_secondary}};
    padding: {{space_sm}}px {{space_xl}}px {{space_sm}}px {{space_md}}px;
    border-radius: {{radius_md}}px;
}

QMenu::item:selected { background-color: {{primary}}; color: {{text_on_brand}}; }
QMenu::item:disabled { color: {{text_disabled}}; }
QMenu::icon { padding-left: {{space_sm}}px; }
QMenu::separator { height: 1px; background: {{border}}; margin: {{xxs}}px {{space_sm}}px; }
QMenu::indicator {
    width: 14px; height: 14px;
    padding-left: {{space_sm}}px;
    border: 1px solid {{control_border}};
    border-radius: 3px;
    background: {{surface_sunken}};
}
QMenu::indicator:exclusive { border-radius: 7px; }
QMenu::indicator:checked { background: {{primary}}; border-color: {{primary}}; }
QMenu::indicator:exclusive:checked { border: 4px solid {{primary}}; background: {{secondary}}; }
QMenu::indicator:disabled { border-color: {{border}}; background: {{surface_sunken}}; }
QMenu::right-arrow { image: url(:/lichii/icons/chevron_right.png); width: 12px; height: 12px; }

QPushButton {
    background-color: {{surface_elevated}};
    color: {{text}};
    border: 1px solid {{border}};
    border-radius: {{radius_md}}px;
    padding: 0 {{space_lg}}px;
    min-height: {{control_height}}px;
}

QPushButton:hover { background-color: {{surface_hover}}; border-color: {{border}}; }
QPushButton:pressed,
QPushButton:checked { background-color: {{surface_pressed}}; }
QPushButton:focus { border-color: {{border_focus}}; }

QPushButton:default {
    background-color: {{primary}};
    border-color: {{primary}};
    color: {{text_on_brand}};
    font-weight: 600;
}
QPushButton:default:hover { background-color: {{primary_hover}}; border-color: {{primary_hover}}; }
QPushButton:default:pressed { background-color: {{primary_pressed}}; border-color: {{primary_pressed}}; }

QPushButton[zenchiiVariant="secondary"] {
    background-color: {{primary_soft}};
    border-color: {{border_focus}};
    color: {{text}};
}
QPushButton[zenchiiVariant="secondary"]:hover { background-color: {{surface_hover}}; }
QPushButton[zenchiiVariant="subtle"] {
    background-color: transparent;
    border-color: transparent;
    color: {{text_secondary}};
}
QPushButton[zenchiiVariant="subtle"]:hover { background-color: {{surface_hover}}; color: {{text}}; }
QPushButton[zenchiiVariant="destructive"] {
    background-color: {{error}};
    border-color: {{error}};
    color: {{text_on_brand}};
}
QPushButton[zenchiiVariant="destructive"]:hover { background-color: {{error}}; }

QPushButton:disabled,
QPushButton[zenchiiVariant]:disabled {
    background-color: {{surface_sunken}};
    border-color: {{border_subtle}};
    color: {{text_disabled}};
}

QPushButton::menu-indicator {
    image: url(:/lichii/icons/chevron_down.png);
    subcontrol-position: right center;
    subcontrol-origin: padding;
    right: {{space_sm}}px;
    width: 12px;
    height: 12px;
}

QToolButton {
    background-color: transparent;
    border-radius: {{radius_sm}}px;
    padding: {{xs}}px;
}
QToolButton:hover { background-color: {{surface_hover}}; }
QToolButton:checked { background-color: {{primary_soft}}; }
QToolButton:focus { border: 1px solid {{border_focus}}; }
QToolButton::menu-indicator { image: none; }

QLineEdit,
QTextEdit,
QPlainTextEdit,
QSpinBox,
QDoubleSpinBox,
QDateEdit,
QTimeEdit,
QDateTimeEdit {
    background-color: {{surface_sunken}};
    color: {{text}};
    border: 1px solid {{border}};
    border-radius: {{radius_md}}px;
    padding: {{xs}}px {{space_md}}px;
    min-height: {{control_height}}px;
    selection-background-color: {{primary}};
    selection-color: {{text_on_brand}};
}
QLineEdit:hover,
QTextEdit:hover,
QPlainTextEdit:hover,
QSpinBox:hover,
QDoubleSpinBox:hover { border-color: {{border_focus}}; }
QLineEdit:focus,
QTextEdit:focus,
QPlainTextEdit:focus,
QSpinBox:focus,
QDoubleSpinBox:focus { border: 1px solid {{border_focus}}; }
QLineEdit:disabled,
QSpinBox:disabled,
QDoubleSpinBox:disabled { color: {{text_disabled}}; background-color: {{surface_sunken}}; }

QComboBox {
    background-color: {{surface_elevated}};
    color: {{text}};
    border: 1px solid {{border}};
    border-radius: {{radius_md}}px;
    padding: {{xs}}px {{space_md}}px;
    min-height: {{control_height}}px;
}
QComboBox:hover { border-color: {{border_focus}}; }
QComboBox:focus { border: 1px solid {{border_focus}}; }
QComboBox:disabled { color: {{text_disabled}}; background-color: {{surface_sunken}}; }
QComboBox::drop-down { border: 0; width: 22px; subcontrol-origin: padding; subcontrol-position: right center; }
QComboBox::down-arrow { image: url(:/lichii/icons/chevron_down.png); width: 12px; height: 12px; }
QComboBox QAbstractItemView {
    background-color: {{surface_elevated}};
    border: 1px solid {{border}};
    border-radius: {{radius_md}}px;
    selection-background-color: {{primary}};
    selection-color: {{text_on_brand}};
    padding: {{xxs}}px;
}

QCheckBox,
QRadioButton {
    background-color: transparent;
    color: {{text_secondary}};
    spacing: {{space_sm}}px;
    padding: {{xs}}px {{xxs}}px;
}
QCheckBox:hover,
QRadioButton:hover { color: {{text}}; }
QCheckBox:disabled,
QRadioButton:disabled { color: {{text_disabled}}; }
QCheckBox::indicator,
QRadioButton::indicator {
    width: 16px; height: 16px;
    border: 1px solid {{control_border}};
    background: {{surface_sunken}};
}
QCheckBox::indicator { border-radius: {{radius_sm}}px; }
QRadioButton::indicator { border-radius: 8px; }
QCheckBox::indicator:hover,
QRadioButton::indicator:hover { border-color: {{primary_hover}}; background: {{surface_hover}}; }
QCheckBox::indicator:checked { background: {{primary}}; border-color: {{primary}}; }
QCheckBox::indicator:checked:hover { background: {{primary_hover}}; border-color: {{primary_hover}}; }
QCheckBox::indicator:indeterminate { background: {{secondary}}; border-color: {{secondary}}; }
QRadioButton::indicator:checked { border: 4px solid {{primary}}; background: {{secondary}}; }
QRadioButton::indicator:checked:hover { border-color: {{primary_hover}}; }
QCheckBox::indicator:disabled,
QRadioButton::indicator:disabled { background: {{surface_sunken}}; border-color: {{border}}; }

QSlider::groove:horizontal { height: 4px; background: {{surface_hover}}; border-radius: 2px; }
QSlider::handle:horizontal {
    width: 14px; height: 14px; margin: -5px 0;
    background: {{primary}}; border-radius: 7px;
}
QSlider::handle:horizontal:hover { background: {{primary_hover}}; }
QSlider::sub-page:horizontal { background: {{primary}}; border-radius: 2px; }
QSlider::groove:vertical { width: 4px; background: {{surface_hover}}; border-radius: 2px; }
QSlider::handle:vertical {
    width: 14px; height: 14px; margin: 0 -5px;
    background: {{primary}}; border-radius: 7px;
}
QSlider::sub-page:vertical { background: {{primary}}; border-radius: 2px; }
QSlider::handle:disabled { background: {{border}}; }

QTabWidget::pane { background-color: {{surface_sunken}}; border: 1px solid {{border_subtle}}; border-radius: {{radius_md}}px; }
QTabBar::tab {
    background-color: {{surface_sunken}};
    color: {{text_muted}};
    border: 1px solid transparent;
    border-radius: {{radius_sm}}px;
    padding: {{space_sm}}px {{space_lg}}px;
}
QTabBar::tab:hover { color: {{text}}; background-color: {{surface_hover}}; }
QTabBar::tab:selected {
    background-color: {{surface_elevated}};
    color: {{text}};
    border-color: {{border_focus}};
}
QTabBar::tab:disabled { color: {{text_disabled}}; }

QScrollArea { background-color: transparent; border: 0; }
QScrollBar:vertical { background: {{surface_sunken}}; width: 12px; margin: 0; border-radius: 6px; }
QScrollBar::handle:vertical { background: {{border}}; border-radius: 6px; min-height: 28px; margin: {{xxs}}px; }
QScrollBar::handle:vertical:hover { background: {{primary}}; }
QScrollBar::add-line:vertical,
QScrollBar::sub-line:vertical { height: 0; }
QScrollBar:horizontal { background: {{surface_sunken}}; height: 12px; margin: 0; border-radius: 6px; }
QScrollBar::handle:horizontal { background: {{border}}; border-radius: 6px; min-width: 28px; margin: {{xxs}}px; }
QScrollBar::handle:horizontal:hover { background: {{primary}}; }
QScrollBar::add-line:horizontal,
QScrollBar::sub-line:horizontal { width: 0; }

QTreeView,
QListView,
QTableView,
QListWidget,
QTreeWidget,
QTableWidget {
    background-color: {{surface_sunken}};
    alternate-background-color: {{surface}};
    color: {{text}};
    border: 1px solid {{border_subtle}};
    border-radius: {{radius_md}}px;
    selection-background-color: {{primary}};
    selection-color: {{text_on_brand}};
}
QTreeView::item:hover,
QListView::item:hover { background-color: {{surface_hover}}; }
QHeaderView::section {
    background-color: {{surface_elevated}};
    color: {{text_secondary}};
    border: 0;
    border-bottom: 1px solid {{border}};
    padding: {{space_sm}}px {{space_md}}px;
}
QHeaderView::section:checked { color: {{primary_hover}}; }

QProgressBar {
    background-color: {{surface_sunken}};
    border: 1px solid {{border}};
    border-radius: {{radius_sm}}px;
    height: 8px;
    text-align: center;
    color: {{text}};
}
QProgressBar::chunk { background-color: {{primary}}; border-radius: {{radius_sm}}px; }

QGroupBox {
    background-color: {{surface}};
    border: 1px solid {{border}};
    border-radius: {{radius_lg}}px;
    margin-top: {{space_lg}}px;
    padding: {{space_lg}}px;
}
QGroupBox::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: {{space_md}}px;
    padding: 0 {{xxs}}px;
    color: {{primary_hover}};
    font-weight: 600;
}

QSplitter::handle { background-color: {{border_subtle}}; }
QStatusBar { background-color: {{surface_sunken}}; color: {{text_muted}}; }
QStatusBar::item { border: 0; }
QDockWidget::title { background-color: {{surface}}; padding: {{space_sm}}px; }
QDialogButtonBox { button-layout: Action; }
)zenchii");

    static const QVector<QPair<QString, QString>> replacements{
        {QStringLiteral("{{font_family}}"), Token(Typography::family)},
        {QStringLiteral("{{mono_family}}"), Token(Typography::mono_family)},
        {QStringLiteral("{{ui_size}}"), Number(Typography::ui_point_size)},
        {QStringLiteral("{{small_size}}"), Number(Typography::small_point_size)},
        {QStringLiteral("{{title_size}}"), Number(Typography::title_point_size)},
        {QStringLiteral("{{page_title_size}}"), Number(Typography::page_title_point_size)},
        {QStringLiteral("{{background}}"), Token(Color::background)},
        {QStringLiteral("{{surface}}"), Token(Color::surface)},
        {QStringLiteral("{{surface_elevated}}"), Token(Color::surface_elevated)},
        {QStringLiteral("{{surface_hover}}"), Token(Color::surface_hover)},
        {QStringLiteral("{{surface_pressed}}"), Token(Color::surface_pressed)},
        {QStringLiteral("{{surface_sunken}}"), Token(Color::surface_sunken)},
        {QStringLiteral("{{primary}}"), Token(Color::primary)},
        {QStringLiteral("{{primary_hover}}"), Token(Color::primary_hover)},
        {QStringLiteral("{{primary_pressed}}"), Token(Color::primary_pressed)},
        {QStringLiteral("{{primary_soft}}"), Token(Color::primary_soft)},
        {QStringLiteral("{{primary_soft_strong}}"), QStringLiteral("rgba(139, 92, 246, 0.38)")},
        {QStringLiteral("{{border_focus}}"), Token(Color::border_focus)},
        {QStringLiteral("{{secondary}}"), Token(Color::secondary)},
        {QStringLiteral("{{text}}"), Token(Color::text)},
        {QStringLiteral("{{text_secondary}}"), Token(Color::text_secondary)},
        {QStringLiteral("{{text_muted}}"), Token(Color::text_muted)},
        {QStringLiteral("{{text_disabled}}"), Token(Color::text_disabled)},
        {QStringLiteral("{{text_on_brand}}"), Token(Color::text_on_brand)},
        {QStringLiteral("{{border}}"), Token(Color::border)},
        {QStringLiteral("{{border_subtle}}"), Token(Color::border_subtle)},
        {QStringLiteral("{{control_border}}"), Token(Color::control_border)},
        {QStringLiteral("{{success}}"), Token(Color::success)},
        {QStringLiteral("{{warning}}"), Token(Color::warning)},
        {QStringLiteral("{{error}}"), Token(Color::error)},
        {QStringLiteral("{{info}}"), Token(Color::info)},
        {QStringLiteral("{{radius_sm}}"), Number(Radius::sm)},
        {QStringLiteral("{{radius_md}}"), Number(Radius::md)},
        {QStringLiteral("{{radius_lg}}"), Number(Radius::lg)},
        {QStringLiteral("{{xxs}}"), Number(Space::xxs)},
        {QStringLiteral("{{xs}}"), Number(Space::xs)},
        {QStringLiteral("{{space_sm}}"), Number(Space::sm)},
        {QStringLiteral("{{space_md}}"), Number(Space::md)},
        {QStringLiteral("{{space_lg}}"), Number(Space::lg)},
        {QStringLiteral("{{space_xl}}"), Number(Space::xl)},
        {QStringLiteral("{{control_height}}"), Number(Space::control_height)},
    };

    return Fill(css, replacements);
}

void Apply(QApplication& app) {
    InitBrandResources();
    app.setPalette(Palette());
    app.setStyleSheet(StyleSheet());
}

bool HasBrandResources() {
    InitBrandResources();
    return QFile::exists(QStringLiteral(":/zenchii/brand/zenchii-mark.png")) &&
           QFile::exists(QStringLiteral(":/zenchii/brand/zenchii-wordmark.png"));
}

} // namespace Zenchii::Design
