// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QIcon>
#include <QString>

#include "zenchii/product/product_page.h"

class QFrame;
class QLabel;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;
class QWidget;

namespace Zenchii::Product {

/// Plain presentation data supplied by the integration layer from real model rows.
struct GameDetails {
    QString title;
    QString path;
    QString file_type;
    QString size;
    QString play_time;
    QString title_id;
    QIcon icon;
};

class LibraryPage : public ProductPage {
    Q_OBJECT

public:
    explicit LibraryPage(QWidget* parent = nullptr);
    ~LibraryPage() override;

    void SetLibraryWidget(QWidget* widget);
    void SetGameDetails(const GameDetails& details);
    void ClearGameDetails();
    void SetEmptyStateVisible(bool visible);

    [[nodiscard]] QPushButton* AddDirectoryButton() const;
    [[nodiscard]] QPushButton* RescanButton() const;
    [[nodiscard]] QPushButton* LaunchButton() const;
    [[nodiscard]] QPushButton* GameSettingsButton() const;
    [[nodiscard]] QPushButton* OpenFolderButton() const;

signals:
    void addDirectoryRequested();
    void rescanRequested();
    void launchRequested();
    void gameSettingsRequested();
    void openFolderRequested();

private:
    QWidget* BuildEmptyState();

    QStackedWidget* library_stack = nullptr;
    QWidget* library_widget = nullptr;
    QWidget* empty_state = nullptr;
    QFrame* detail_card = nullptr;
    QLabel* detail_icon = nullptr;
    QLabel* detail_title = nullptr;
    QLabel* detail_path = nullptr;
    QLabel* detail_type = nullptr;
    QLabel* detail_size = nullptr;
    QLabel* detail_play_time = nullptr;
    QLabel* detail_title_id = nullptr;
    QPushButton* add_directory_button = nullptr;
    QPushButton* rescan_button = nullptr;
    QPushButton* launch_button = nullptr;
    QPushButton* game_settings_button = nullptr;
    QPushButton* open_folder_button = nullptr;
};

} // namespace Zenchii::Product
