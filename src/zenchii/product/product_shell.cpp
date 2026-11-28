// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "zenchii/product/product_shell.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPixmap>
#include <QStackedWidget>
#include <QVBoxLayout>

#include "zenchii/design/tokens.h"

namespace Zenchii::Product {

ProductShell::ProductShell(QWidget* parent) : QWidget(parent) {
    using namespace Zenchii::Design;

    setObjectName(QStringLiteral("ZenchiiProductShell"));

    auto* const root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    navigation = new QListWidget(this);
    navigation->setObjectName(QStringLiteral("ZenchiiNavigationRail"));
    navigation->setProperty("zenchiiSurface", QStringLiteral("raised"));
    navigation->setFixedWidth(216);
    navigation->setSpacing(Space::xs);
    navigation->setSelectionMode(QAbstractItemView::SingleSelection);
    navigation->setMovement(QListView::Static);
    navigation->setFocusPolicy(Qt::StrongFocus);
    navigation->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    root->addWidget(navigation);

    auto* const content = new QWidget(this);
    content->setObjectName(QStringLiteral("ZenchiiProductContent"));
    auto* const content_layout = new QVBoxLayout(content);
    content_layout->setContentsMargins(0, 0, 0, 0);
    content_layout->setSpacing(0);

    pages = new QStackedWidget(content);
    pages->setObjectName(QStringLiteral("ZenchiiPageStack"));

    // Index 0 is reserved for emulation/loading surfaces owned by the inherited frontend.
    session_host = new QWidget(pages);
    session_host->setObjectName(QStringLiteral("ZenchiiSessionHost"));
    auto* const session_layout = new QVBoxLayout(session_host);
    session_layout->setContentsMargins(0, 0, 0, 0);
    session_layout->setSpacing(0);
    pages->addWidget(session_host);
    content_layout->addWidget(pages, 1);

    status_label = new QLabel(content);
    status_label->setObjectName(QStringLiteral("ZenchiiStatusLabel"));
    status_label->setProperty("zenchiiRole", QStringLiteral("metadata"));
    status_label->setContentsMargins(Space::page_margin, Space::sm, Space::page_margin,
                                     Space::sm);
    status_label->setWordWrap(true);
    status_label->setVisible(false);
    content_layout->addWidget(status_label);

    root->addWidget(content, 1);

    connect(navigation, &QListWidget::currentRowChanged, this,
            &ProductShell::OnNavigationRowChanged);
}

ProductShell::~ProductShell() = default;

int ProductShell::AddPage(const QString& id, const QString& title, const QIcon& icon,
                          QWidget* page, const QString& tooltip) {
    if (id.isEmpty() || page == nullptr || page_stack_indices.contains(id)) {
        return -1;
    }

    auto* const item = new QListWidgetItem(icon, title, navigation);
    item->setData(Qt::UserRole, id);
    item->setToolTip(tooltip.isEmpty() ? title : tooltip);
    item->setSizeHint(QSize(0, Design::Space::control_height + Design::Space::md));
    navigation->addItem(item);

    const int stack_index = pages->addWidget(page);
    page_ids.append(id);
    page_stack_indices.insert(id, stack_index);
    return stack_index;
}

bool ProductShell::HasPage(const QString& id) const {
    return page_stack_indices.contains(id);
}

QString ProductShell::CurrentPage() const {
    return current_page_id;
}

QWidget* ProductShell::Page(const QString& id) const {
    const auto it = page_stack_indices.constFind(id);
    if (it == page_stack_indices.cend()) {
        return nullptr;
    }
    return pages->widget(*it);
}

QWidget* ProductShell::SessionHost() const {
    return session_host;
}

void ProductShell::AddSessionWidget(QWidget* widget) {
    if (widget != nullptr && widget->parentWidget() != session_host) {
        session_host->layout()->addWidget(widget);
    }
}

void ProductShell::RemoveSessionWidget(QWidget* widget) {
    if (widget == nullptr) {
        return;
    }
    session_host->layout()->removeWidget(widget);
    widget->setParent(nullptr);
}

void ProductShell::SetImmersiveMode(bool enabled) {
    if (immersive_mode == enabled) {
        return;
    }

    immersive_mode = enabled;
    if (immersive_mode) {
        status_visible_before_immersive = status_label->isVisible();
        navigation->hide();
        status_label->hide();
    } else {
        navigation->show();
        status_label->setVisible(status_visible_before_immersive &&
                                 !status_label->text().isEmpty());
    }
}

bool ProductShell::IsImmersiveMode() const {
    return immersive_mode;
}

void ProductShell::SetCurrentPage(const QString& id) {
    const auto it = page_stack_indices.constFind(id);
    if (it == page_stack_indices.cend()) {
        return;
    }

    current_page_id = id;
    last_product_page_id = id;
    pages->setCurrentIndex(*it);
    SyncNavigation(id);
    emit CurrentPageChanged(id);
}

void ProductShell::ShowSessionView() {
    pages->setCurrentIndex(0);
    updating_navigation = true;
    navigation->setCurrentRow(-1);
    updating_navigation = false;
}

void ProductShell::ShowProductView() {
    if (last_product_page_id.isEmpty()) {
        if (!page_ids.isEmpty()) {
            SetCurrentPage(page_ids.first());
        }
        return;
    }
    SetCurrentPage(last_product_page_id);
}

void ProductShell::SetStatusMessage(const QString& message) {
    status_label->setText(message);
    status_label->setProperty("zenchiiSemantic", {});
    status_label->setVisible(!immersive_mode && !message.isEmpty());
    status_label->style()->polish(status_label);
}

void ProductShell::SetStatusError(const QString& message) {
    status_label->setText(message);
    status_label->setProperty("zenchiiSemantic", QStringLiteral("error"));
    status_label->setVisible(!immersive_mode && !message.isEmpty());
    status_label->style()->polish(status_label);
}

void ProductShell::ClearStatus() {
    status_label->clear();
    status_label->setProperty("zenchiiSemantic", {});
    status_label->setVisible(false);
    status_label->style()->polish(status_label);
}

void ProductShell::OnNavigationRowChanged(int row) {
    if (updating_navigation || row < 0 || row >= page_ids.size()) {
        return;
    }
    SetCurrentPage(page_ids.at(row));
}

void ProductShell::SyncNavigation(const QString& id) {
    updating_navigation = true;
    const int row = page_ids.indexOf(id);
    navigation->setCurrentRow(row);
    updating_navigation = false;
}

} // namespace Zenchii::Product
