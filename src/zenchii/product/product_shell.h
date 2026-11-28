// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QHash>
#include <QIcon>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QListWidget;
class QStackedWidget;

namespace Zenchii::Product {

/// Application-level navigation and content host.
/// The shell knows about pages and status only; it never references emulator types.
class ProductShell : public QWidget {
    Q_OBJECT

public:
    explicit ProductShell(QWidget* parent = nullptr);
    ~ProductShell() override;

    /// Adds a real destination to the navigation rail. Returns the stack index.
    int AddPage(const QString& id, const QString& title, const QIcon& icon, QWidget* page,
                const QString& tooltip = {});

    [[nodiscard]] bool HasPage(const QString& id) const;
    [[nodiscard]] QString CurrentPage() const;
    [[nodiscard]] QWidget* Page(const QString& id) const;

    /// Container used by the integration layer for loading/render widgets during a session.
    [[nodiscard]] QWidget* SessionHost() const;
    void AddSessionWidget(QWidget* widget);
    void RemoveSessionWidget(QWidget* widget);

    /// Hides application chrome that must not cover a fullscreen game. The navigation rail and
    /// status label are restored to their previous visibility when immersive mode is left.
    void SetImmersiveMode(bool enabled);
    [[nodiscard]] bool IsImmersiveMode() const;

public slots:
    void SetCurrentPage(const QString& id);
    void ShowSessionView();
    void ShowProductView();
    void SetStatusMessage(const QString& message);
    void SetStatusError(const QString& message);
    void ClearStatus();

signals:
    void CurrentPageChanged(const QString& id);

private slots:
    void OnNavigationRowChanged(int row);

private:
    void SyncNavigation(const QString& id);

    QListWidget* navigation = nullptr;
    QStackedWidget* pages = nullptr;
    QWidget* session_host = nullptr;
    QLabel* status_label = nullptr;
    QStringList page_ids;
    QHash<QString, int> page_stack_indices;
    QString current_page_id;
    QString last_product_page_id;
    bool updating_navigation = false;
    bool immersive_mode = false;
    bool status_visible_before_immersive = false;
};

} // namespace Zenchii::Product
