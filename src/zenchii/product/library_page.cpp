// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "zenchii/product/library_page.h"

#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

#include "zenchii/design/tokens.h"

namespace Zenchii::Product {

LibraryPage::LibraryPage(QWidget* parent)
    : ProductPage(tr("Game Library"),
                  tr("Browse games found in your own directories. Search, select, and launch from "
                     "one place."),
                  parent) {
    using namespace Zenchii::Design;

    add_directory_button =
        AddAction(tr("Add Game Directory"), {}, tr("Add a folder that contains your games."),
                  QStringLiteral("secondary"));
    rescan_button = AddAction(tr("Rescan"), {}, tr("Scan configured directories again."),
                              QStringLiteral("subtle"));
    launch_button = AddAction(tr("Launch Game"), {}, tr("Start the selected game."));
    game_settings_button =
        AddAction(tr("Game Settings"), {}, tr("Open settings for the selected game."),
                  QStringLiteral("subtle"));
    open_folder_button = AddAction(tr("Open Folder"), {},
                                   tr("Open the folder containing the selected game."),
                                   QStringLiteral("subtle"));

    launch_button->setObjectName(QStringLiteral("ZenchiiLaunchButton"));
    add_directory_button->setObjectName(QStringLiteral("ZenchiiAddDirectoryButton"));
    rescan_button->setObjectName(QStringLiteral("ZenchiiRescanButton"));
    launch_button->setEnabled(false);
    game_settings_button->setEnabled(false);
    open_folder_button->setEnabled(false);

    connect(add_directory_button, &QPushButton::clicked, this,
            &LibraryPage::addDirectoryRequested);
    connect(rescan_button, &QPushButton::clicked, this, &LibraryPage::rescanRequested);
    connect(launch_button, &QPushButton::clicked, this, &LibraryPage::launchRequested);
    connect(game_settings_button, &QPushButton::clicked, this,
            &LibraryPage::gameSettingsRequested);
    connect(open_folder_button, &QPushButton::clicked, this, &LibraryPage::openFolderRequested);

    auto* const splitter_host = new QWidget(this);
    auto* const split_layout = new QHBoxLayout(splitter_host);
    split_layout->setContentsMargins(0, 0, 0, 0);
    split_layout->setSpacing(Space::lg);

    library_stack = new QStackedWidget(splitter_host);
    library_stack->setObjectName(QStringLiteral("ZenchiiLibraryStack"));
    empty_state = BuildEmptyState();
    library_stack->addWidget(empty_state);

    detail_card = new QFrame(splitter_host);
    detail_card->setObjectName(QStringLiteral("ZenchiiGameDetails"));
    detail_card->setProperty("zenchiiSurface", QStringLiteral("card"));
    detail_card->setMinimumWidth(260);
    detail_card->setMaximumWidth(360);

    auto* const detail_layout = new QVBoxLayout(detail_card);
    detail_layout->setSpacing(Space::sm);
    detail_icon = new QLabel(detail_card);
    detail_icon->setAlignment(Qt::AlignCenter);
    detail_icon->setMinimumHeight(128);
    detail_title = new QLabel(tr("No game selected"), detail_card);
    detail_title->setProperty("zenchiiRole", QStringLiteral("title"));
    detail_title->setWordWrap(true);
    detail_path = new QLabel(detail_card);
    detail_path->setProperty("zenchiiRole", QStringLiteral("metadata"));
    detail_path->setWordWrap(true);
    detail_type = new QLabel(detail_card);
    detail_size = new QLabel(detail_card);
    detail_play_time = new QLabel(detail_card);
    detail_title_id = new QLabel(detail_card);
    for (auto* const label : {detail_type, detail_size, detail_play_time, detail_title_id}) {
        label->setProperty("zenchiiRole", QStringLiteral("metadata"));
        label->setWordWrap(true);
    }

    detail_layout->addWidget(detail_icon);
    detail_layout->addWidget(detail_title);
    detail_layout->addWidget(detail_path);
    detail_layout->addSpacing(Space::md);
    detail_layout->addWidget(detail_type);
    detail_layout->addWidget(detail_size);
    detail_layout->addWidget(detail_play_time);
    detail_layout->addWidget(detail_title_id);
    detail_layout->addStretch(1);
    ClearGameDetails();

    split_layout->addWidget(library_stack, 1);
    split_layout->addWidget(detail_card);
    SetContent(splitter_host);
}

LibraryPage::~LibraryPage() = default;

QWidget* LibraryPage::BuildEmptyState() {
    using namespace Zenchii::Design;

    auto* const widget = new QWidget(library_stack);
    widget->setObjectName(QStringLiteral("ZenchiiEmptyLibraryState"));
    widget->setProperty("zenchiiSurface", QStringLiteral("card"));
    auto* const layout = new QVBoxLayout(widget);
    layout->setAlignment(Qt::AlignCenter);
    layout->setSpacing(Space::md);
    layout->setContentsMargins(Space::xl, Space::xl, Space::xl, Space::xl);

    auto* const mark = new QLabel(widget);
    const QPixmap pixmap(QStringLiteral(":/zenchii/brand/zenchii-mark.png"));
    if (!pixmap.isNull()) {
        mark->setPixmap(pixmap.scaled(72, 72, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    mark->setAlignment(Qt::AlignCenter);

    auto* const heading = new QLabel(tr("No games discovered yet"), widget);
    heading->setProperty("zenchiiRole", QStringLiteral("title"));
    heading->setAlignment(Qt::AlignCenter);

    auto* const body = new QLabel(
        tr("Add a directory containing games you own. Zenchii scans that folder locally and shows "
           "the games it finds here. No account or download is required."),
        widget);
    body->setWordWrap(true);
    body->setAlignment(Qt::AlignCenter);
    body->setMaximumWidth(520);
    body->setProperty("zenchiiRole", QStringLiteral("metadata"));

    auto* const formats = new QLabel(
        tr("Supported files include Nintendo Switch and Nintendo Switch 2 game dumps, NUP packages, "
           "and loose game directories."),
        widget);
    formats->setWordWrap(true);
    formats->setAlignment(Qt::AlignCenter);
    formats->setMaximumWidth(520);
    formats->setProperty("zenchiiRole", QStringLiteral("metadata"));

    auto* const button = new QPushButton(tr("Add Game Directory"), widget);
    button->setObjectName(QStringLiteral("ZenchiiEmptyAddDirectoryButton"));
    button->setProperty("zenchiiVariant", QStringLiteral("secondary"));
    connect(button, &QPushButton::clicked, this, &LibraryPage::addDirectoryRequested);

    layout->addWidget(mark);
    layout->addWidget(heading);
    layout->addWidget(body);
    layout->addWidget(formats);
    layout->addSpacing(Space::md);
    layout->addWidget(button, 0, Qt::AlignCenter);
    return widget;
}

void LibraryPage::SetLibraryWidget(QWidget* widget) {
    if (library_widget == widget) {
        return;
    }
    if (library_widget != nullptr) {
        library_stack->removeWidget(library_widget);
    }
    library_widget = widget;
    if (library_widget != nullptr) {
        library_stack->insertWidget(0, library_widget);
    }
}

void LibraryPage::SetGameDetails(const GameDetails& details) {
    const QIcon icon = details.icon.isNull() ? QIcon(QStringLiteral(":/zenchii/brand/zenchii-mark.png"))
                                             : details.icon;
    detail_icon->setPixmap(icon.pixmap(96, 96));
    detail_title->setText(details.title.isEmpty() ? tr("Unknown game") : details.title);

    const QFontMetrics metrics(detail_path->font());
    detail_path->setText(metrics.elidedText(details.path, Qt::ElideMiddle, 320));
    detail_path->setToolTip(details.path);

    detail_type->setText(tr("Type: %1").arg(details.file_type.isEmpty() ? tr("Unknown")
                                                                       : details.file_type));
    detail_size->setText(tr("Size: %1").arg(details.size.isEmpty() ? tr("Unknown") : details.size));
    detail_play_time->setText(tr("Play time: %1")
                                  .arg(details.play_time.isEmpty() ? tr("Never played")
                                                                   : details.play_time));
    detail_title_id->setText(tr("Title ID: %1")
                                 .arg(details.title_id.isEmpty() ? tr("Unknown") : details.title_id));

    launch_button->setEnabled(!details.path.isEmpty() && QFileInfo(details.path).exists());
    game_settings_button->setEnabled(!details.path.isEmpty() && QFileInfo(details.path).exists());
    open_folder_button->setEnabled(!details.path.isEmpty() && QFileInfo(details.path).exists());
}

void LibraryPage::ClearGameDetails() {
    detail_icon->clear();
    detail_title->setText(tr("No game selected"));
    detail_path->clear();
    detail_type->setText(tr("Type: —"));
    detail_size->setText(tr("Size: —"));
    detail_play_time->setText(tr("Play time: —"));
    detail_title_id->setText(tr("Title ID: —"));
    launch_button->setEnabled(false);
    game_settings_button->setEnabled(false);
    open_folder_button->setEnabled(false);
}

void LibraryPage::SetEmptyStateVisible(bool visible) {
    if (library_stack == nullptr) {
        return;
    }
    if (visible) {
        library_stack->setCurrentWidget(empty_state);
    } else if (library_widget != nullptr) {
        library_stack->setCurrentWidget(library_widget);
    }
}

QPushButton* LibraryPage::AddDirectoryButton() const {
    return add_directory_button;
}

QPushButton* LibraryPage::RescanButton() const {
    return rescan_button;
}

QPushButton* LibraryPage::LaunchButton() const {
    return launch_button;
}

QPushButton* LibraryPage::GameSettingsButton() const {
    return game_settings_button;
}

QPushButton* LibraryPage::OpenFolderButton() const {
    return open_folder_button;
}

} // namespace Zenchii::Product
