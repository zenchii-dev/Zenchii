// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QStringList>

#include "zenchii/product/product_page.h"

class QLabel;
class QListWidget;
class QPushButton;

namespace Zenchii::Product {

/// Real view of configured game directories. The integration layer supplies the paths and
/// performs all filesystem/configuration work through the inherited systems.
class DirectoriesPage : public ProductPage {
    Q_OBJECT

public:
    explicit DirectoriesPage(QWidget* parent = nullptr);
    ~DirectoriesPage() override;

    void SetDirectories(const QStringList& paths);

signals:
    void addRequested();
    void rescanRequested();
    void openRequested(int index);
    void removeRequested(int index);

private slots:
    void OnSelectionChanged(int row);

private:
    QListWidget* directories = nullptr;
    QLabel* summary = nullptr;
    QPushButton* add_button = nullptr;
    QPushButton* rescan_button = nullptr;
    QPushButton* open_button = nullptr;
    QPushButton* remove_button = nullptr;
};

} // namespace Zenchii::Product
