// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QHash>
#include <QIcon>
#include <QString>

#include "zenchii/product/product_page.h"

class QPushButton;

namespace Zenchii::Product {

/// Page for real inherited dialogs/actions. Every entry is wired by the integration layer.
class ActionPage : public ProductPage {
    Q_OBJECT

public:
    explicit ActionPage(const QString& title, const QString& description,
                        QWidget* parent = nullptr);
    ~ActionPage() override;

    QPushButton* AddEntry(const QString& id, const QString& title, const QString& description,
                          const QIcon& icon = {});
    [[nodiscard]] QPushButton* Entry(const QString& id) const;

private:
    QHash<QString, QPushButton*> entries;
};

} // namespace Zenchii::Product
