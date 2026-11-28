// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QIcon>
#include <QString>
#include <QWidget>

class QHBoxLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace Zenchii::Product {

/// Shared page frame used by every Zenchii product destination.
/// It owns presentation only; callers connect the returned buttons to real actions.
class ProductPage : public QWidget {
    Q_OBJECT

public:
    explicit ProductPage(const QString& title, const QString& description,
                         QWidget* parent = nullptr);
    ~ProductPage() override;

    void SetDescription(const QString& description);

    /// Adds a page-level action and returns it so an integration layer can wire real behavior.
    QPushButton* AddAction(const QString& text, const QIcon& icon = {},
                           const QString& tooltip = {}, const QString& variant = {});

    /// Installs the page's main widget. Ownership follows Qt parent/child semantics.
    void SetContent(QWidget* widget);

protected:
    [[nodiscard]] QVBoxLayout* ContentLayout() const;

private:
    QLabel* title_label = nullptr;
    QLabel* description_label = nullptr;
    QHBoxLayout* actions_layout = nullptr;
    QVBoxLayout* content_layout = nullptr;
};

} // namespace Zenchii::Product
