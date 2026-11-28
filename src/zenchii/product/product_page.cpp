// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "zenchii/product/product_page.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "zenchii/design/tokens.h"

namespace Zenchii::Product {

ProductPage::ProductPage(const QString& title, const QString& description, QWidget* parent)
    : QWidget(parent) {
    using namespace Zenchii::Design;

    setObjectName(QStringLiteral("ZenchiiProductPage"));

    auto* const root = new QVBoxLayout(this);
    root->setContentsMargins(Space::page_margin, Space::page_margin, Space::page_margin,
                             Space::page_margin);
    root->setSpacing(Space::lg);

    title_label = new QLabel(title, this);
    title_label->setObjectName(QStringLiteral("ZenchiiPageTitle"));
    title_label->setProperty("zenchiiRole", QStringLiteral("page-title"));
    title_label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(title_label);

    description_label = new QLabel(description, this);
    description_label->setObjectName(QStringLiteral("ZenchiiPageDescription"));
    description_label->setWordWrap(true);
    description_label->setProperty("zenchiiRole", QStringLiteral("metadata"));
    root->addWidget(description_label);

    actions_layout = new QHBoxLayout;
    actions_layout->setSpacing(Space::sm);
    actions_layout->addStretch(1);
    root->addLayout(actions_layout);

    content_layout = new QVBoxLayout;
    content_layout->setSpacing(Space::md);
    root->addLayout(content_layout, 1);
}

ProductPage::~ProductPage() = default;

void ProductPage::SetDescription(const QString& description) {
    description_label->setText(description);
}

QPushButton* ProductPage::AddAction(const QString& text, const QIcon& icon,
                                    const QString& tooltip, const QString& variant) {
    using namespace Zenchii::Design;

    auto* const button = new QPushButton(icon, text, this);
    button->setObjectName(QStringLiteral("ZenchiiPageAction_") + text);
    button->setMinimumHeight(Space::control_height);
    button->setToolTip(tooltip.isEmpty() ? text : tooltip);
    if (!variant.isEmpty()) {
        button->setProperty("zenchiiVariant", variant);
    }
    actions_layout->insertWidget(actions_layout->count() - 1, button);
    return button;
}

void ProductPage::SetContent(QWidget* widget) {
    while (content_layout->count() > 0) {
        auto* const item = content_layout->takeAt(0);
        delete item;
    }
    if (widget != nullptr) {
        content_layout->addWidget(widget);
    }
}

QVBoxLayout* ProductPage::ContentLayout() const {
    return content_layout;
}

} // namespace Zenchii::Product
