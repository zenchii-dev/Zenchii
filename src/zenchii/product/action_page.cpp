// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "zenchii/product/action_page.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "zenchii/design/tokens.h"

namespace Zenchii::Product {

ActionPage::ActionPage(const QString& title, const QString& description, QWidget* parent)
    : ProductPage(title, description, parent) {}

ActionPage::~ActionPage() = default;

QPushButton* ActionPage::AddEntry(const QString& id, const QString& title,
                                  const QString& description, const QIcon& icon) {
    using namespace Zenchii::Design;

    auto* const row = new QFrame(this);
    row->setObjectName(QStringLiteral("ZenchiiActionRow_") + id);
    row->setProperty("zenchiiSurface", QStringLiteral("card"));
    auto* const layout = new QHBoxLayout(row);
    layout->setContentsMargins(Space::lg, Space::md, Space::lg, Space::md);
    layout->setSpacing(Space::lg);

    auto* const button = new QPushButton(icon, title, row);
    button->setObjectName(QStringLiteral("ZenchiiActionButton_") + id);
    button->setProperty("zenchiiVariant", QStringLiteral("secondary"));
    button->setMinimumWidth(180);
    button->setToolTip(description);

    auto* const text = new QLabel(description, row);
    text->setWordWrap(true);
    text->setProperty("zenchiiRole", QStringLiteral("metadata"));

    layout->addWidget(button);
    layout->addWidget(text, 1);
    ContentLayout()->addWidget(row);
    entries.insert(id, button);
    return button;
}

QPushButton* ActionPage::Entry(const QString& id) const {
    return entries.value(id, nullptr);
}

} // namespace Zenchii::Product
