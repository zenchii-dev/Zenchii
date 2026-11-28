// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "zenchii/product/directories_page.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPushButton>
#include <QVBoxLayout>

#include "zenchii/design/tokens.h"

namespace Zenchii::Product {

DirectoriesPage::DirectoriesPage(QWidget* parent)
    : ProductPage(tr("Game Directories"),
                  tr("Folders that Zenchii scans for games you own. Changes are saved with the "
                     "existing emulator configuration."),
                  parent) {
    using namespace Zenchii::Design;

    add_button = AddAction(tr("Add Directory"), {}, tr("Add a directory to scan."),
                           QStringLiteral("secondary"));
    rescan_button = AddAction(tr("Rescan All"), {}, tr("Scan all configured directories again."),
                              QStringLiteral("subtle"));
    open_button = AddAction(tr("Open Folder"), {}, tr("Open the selected directory in Explorer."),
                            QStringLiteral("subtle"));
    remove_button = AddAction(tr("Remove Directory"), {},
                              tr("Stop scanning the selected directory."),
                              QStringLiteral("destructive"));

    connect(add_button, &QPushButton::clicked, this, &DirectoriesPage::addRequested);
    connect(rescan_button, &QPushButton::clicked, this, &DirectoriesPage::rescanRequested);
    connect(open_button, &QPushButton::clicked, this,
            [this] { emit openRequested(directories->currentRow()); });
    connect(remove_button, &QPushButton::clicked, this,
            [this] { emit removeRequested(directories->currentRow()); });

    auto* const host = new QWidget(this);
    auto* const layout = new QVBoxLayout(host);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Space::md);

    directories = new QListWidget(host);
    directories->setObjectName(QStringLiteral("ZenchiiDirectoryList"));
    directories->setAlternatingRowColors(true);

    summary = new QLabel(host);
    summary->setObjectName(QStringLiteral("ZenchiiDirectorySummary"));
    summary->setProperty("zenchiiRole", QStringLiteral("metadata"));

    layout->addWidget(directories, 1);
    layout->addWidget(summary);
    SetContent(host);

    connect(directories, &QListWidget::currentRowChanged, this,
            &DirectoriesPage::OnSelectionChanged);
    OnSelectionChanged(-1);
}

DirectoriesPage::~DirectoriesPage() = default;

void DirectoriesPage::SetDirectories(const QStringList& paths) {
    directories->clear();
    for (const auto& path : paths) {
        auto* const item = new QListWidgetItem(path, directories);
        item->setToolTip(path);
    }
    summary->setText(tr("%1 configured %2")
                         .arg(paths.size())
                         .arg(paths.size() == 1 ? tr("directory") : tr("directories")));
    OnSelectionChanged(directories->currentRow());
}

void DirectoriesPage::OnSelectionChanged(int row) {
    const bool has_selection = row >= 0 && row < directories->count();
    open_button->setEnabled(has_selection);
    remove_button->setEnabled(has_selection);
}

} // namespace Zenchii::Product
