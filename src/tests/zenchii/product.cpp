// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QFile>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QObject>
#include <QPushButton>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QWidget>

#include "zenchii/product/action_page.h"
#include "zenchii/product/directories_page.h"
#include "zenchii/product/library_page.h"
#include "zenchii/product/product_page.h"
#include "zenchii/product/product_shell.h"

namespace {

QApplication& ProductTestApp() {
    static int argc = 1;
    static char arg0[] = "zenchii_product_tests";
    static char* argv[] = {arg0, nullptr};
    static QApplication app(argc, argv);
    return app;
}

QPushButton* FindButton(QWidget* parent, const QString& text) {
    const auto buttons = parent->findChildren<QPushButton*>();
    for (QPushButton* button : buttons) {
        if (button->text() == text) {
            return button;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("Zenchii product shell exposes only real destinations", "[zenchii][product]") {
    ProductTestApp();

    Zenchii::Product::ProductShell shell;
    auto* const navigation =
        shell.findChild<QListWidget*>(QStringLiteral("ZenchiiNavigationRail"));
    auto* const stack = shell.findChild<QStackedWidget*>(QStringLiteral("ZenchiiPageStack"));
    REQUIRE(navigation != nullptr);
    REQUIRE(stack != nullptr);

    CHECK_FALSE(shell.HasPage(QStringLiteral("library")));

    auto* const library = new QWidget(&shell);
    CHECK(shell.AddPage(QStringLiteral("library"), QStringLiteral("Library"), QIcon(), library) ==
          1);
    CHECK(shell.HasPage(QStringLiteral("library")));
    CHECK(shell.Page(QStringLiteral("library")) == library);
    CHECK(shell.AddPage(QStringLiteral("library"), QStringLiteral("Duplicate"), QIcon(),
                        new QWidget(&shell)) == -1);

    auto* const directories = new QWidget(&shell);
    shell.AddPage(QStringLiteral("directories"), QStringLiteral("Directories"), QIcon(),
                  directories);

    int page_changes = 0;
    QObject::connect(&shell, &Zenchii::Product::ProductShell::CurrentPageChanged, &shell,
            [&page_changes](const QString&) { ++page_changes; });

    shell.SetCurrentPage(QStringLiteral("directories"));
    CHECK(shell.CurrentPage() == QStringLiteral("directories"));
    CHECK(navigation->currentRow() == 1);
    CHECK(stack->currentWidget() == directories);
    CHECK(page_changes == 1);

    shell.ShowSessionView();
    CHECK(stack->currentIndex() == 0);
    CHECK(navigation->currentRow() == -1);
    CHECK(shell.CurrentPage() == QStringLiteral("directories"));

    shell.ShowProductView();
    CHECK(stack->currentWidget() == directories);
    CHECK(navigation->currentRow() == 1);
    CHECK(page_changes == 2);
}

TEST_CASE("Zenchii product shell reports product status", "[zenchii][product]") {
    ProductTestApp();

    Zenchii::Product::ProductShell shell;
    auto* const status = shell.findChild<QLabel*>(QStringLiteral("ZenchiiStatusLabel"));
    REQUIRE(status != nullptr);
    CHECK(status->isHidden());

    shell.SetStatusMessage(QStringLiteral("Directory scanned"));
    CHECK_FALSE(status->isHidden());
    CHECK(status->text() == QStringLiteral("Directory scanned"));
    CHECK(status->property("zenchiiSemantic").isNull());

    shell.SetStatusError(QStringLiteral("Scan failed"));
    CHECK(status->property("zenchiiSemantic").toString() == QStringLiteral("error"));

    shell.ClearStatus();
    CHECK(status->isHidden());
    CHECK(status->text().isEmpty());
}

TEST_CASE("Zenchii library page uses real selected-game data", "[zenchii][product]") {
    ProductTestApp();

    QTemporaryDir temporary;
    REQUIRE(temporary.isValid());
    const QString game_path = temporary.filePath(QStringLiteral("game.nsp"));
    QFile game(game_path);
    REQUIRE(game.open(QIODevice::WriteOnly));
    game.write("test");
    game.close();

    Zenchii::Product::LibraryPage page;
    auto* const stack = page.findChild<QStackedWidget*>(QStringLiteral("ZenchiiLibraryStack"));
    auto* const empty =
        page.findChild<QWidget*>(QStringLiteral("ZenchiiEmptyLibraryState"));
    REQUIRE(stack != nullptr);
    REQUIRE(empty != nullptr);
    CHECK(stack->currentWidget() == empty);

    auto* const library = new QWidget(&page);
    page.SetLibraryWidget(library);
    CHECK(stack->indexOf(library) == 0);
    page.SetEmptyStateVisible(false);
    CHECK(stack->currentWidget() == library);

    Zenchii::Product::GameDetails details;
    details.title = QStringLiteral("Real Title");
    details.path = game_path;
    details.file_type = QStringLiteral("NSP");
    details.size = QStringLiteral("1 KiB");
    details.play_time = QStringLiteral("2h");
    details.title_id = QStringLiteral("0100000000000000");
    page.SetGameDetails(details);

    CHECK(page.LaunchButton()->isEnabled());
    CHECK(page.GameSettingsButton()->isEnabled());
    CHECK(page.OpenFolderButton()->isEnabled());

    int launches = 0;
    int settings = 0;
    int folders = 0;
    QObject::connect(page.LaunchButton(), &QPushButton::clicked, &page,
            [&launches] { ++launches; });
    QObject::connect(page.GameSettingsButton(), &QPushButton::clicked, &page,
            [&settings] { ++settings; });
    QObject::connect(page.OpenFolderButton(), &QPushButton::clicked, &page, [&folders] { ++folders; });

    page.LaunchButton()->click();
    page.GameSettingsButton()->click();
    page.OpenFolderButton()->click();
    CHECK(launches == 1);
    CHECK(settings == 1);
    CHECK(folders == 1);

    page.ClearGameDetails();
    CHECK_FALSE(page.LaunchButton()->isEnabled());
    CHECK_FALSE(page.GameSettingsButton()->isEnabled());
    CHECK_FALSE(page.OpenFolderButton()->isEnabled());

    page.SetEmptyStateVisible(true);
    CHECK(stack->currentWidget() == empty);
}

TEST_CASE("Zenchii directories page reports configured paths", "[zenchii][product]") {
    ProductTestApp();

    Zenchii::Product::DirectoriesPage page;
    auto* const list = page.findChild<QListWidget*>(QStringLiteral("ZenchiiDirectoryList"));
    auto* const summary =
        page.findChild<QLabel*>(QStringLiteral("ZenchiiDirectorySummary"));
    REQUIRE(list != nullptr);
    REQUIRE(summary != nullptr);

    page.SetDirectories({QStringLiteral("C:/Games"), QStringLiteral("D:/Backups")});
    CHECK(list->count() == 2);
    CHECK(list->item(0)->text() == QStringLiteral("C:/Games"));
    CHECK(summary->text().contains(QStringLiteral("2 configured directories")));

    auto* const add = FindButton(&page, QStringLiteral("Add Directory"));
    auto* const rescan = FindButton(&page, QStringLiteral("Rescan All"));
    auto* const open = FindButton(&page, QStringLiteral("Open Folder"));
    auto* const remove = FindButton(&page, QStringLiteral("Remove Directory"));
    REQUIRE(add != nullptr);
    REQUIRE(rescan != nullptr);
    REQUIRE(open != nullptr);
    REQUIRE(remove != nullptr);

    CHECK_FALSE(open->isEnabled());
    CHECK_FALSE(remove->isEnabled());

    int adds = 0;
    int rescans = 0;
    int opened = -1;
    int removed = -1;
    QObject::connect(add, &QPushButton::clicked, &page, [&adds] { ++adds; });
    QObject::connect(rescan, &QPushButton::clicked, &page, [&rescans] { ++rescans; });
    QObject::connect(&page, &Zenchii::Product::DirectoriesPage::openRequested, &page,
            [&opened](int index) { opened = index; });
    QObject::connect(&page, &Zenchii::Product::DirectoriesPage::removeRequested, &page,
            [&removed](int index) { removed = index; });

    list->setCurrentRow(1);
    CHECK(open->isEnabled());
    CHECK(remove->isEnabled());
    add->click();
    rescan->click();
    open->click();
    remove->click();
    CHECK(adds == 1);
    CHECK(rescans == 1);
    CHECK(opened == 1);
    CHECK(removed == 1);
}

TEST_CASE("Zenchii action pages expose wired entries only", "[zenchii][product]") {
    ProductTestApp();

    Zenchii::Product::ActionPage page(QStringLiteral("Configuration"),
                                      QStringLiteral("Description"));
    auto* const general =
        page.AddEntry(QStringLiteral("general"), QStringLiteral("General"),
                      QStringLiteral("General settings"), QIcon());
    REQUIRE(general != nullptr);
    CHECK(page.Entry(QStringLiteral("general")) == general);
    CHECK(general->objectName() == QStringLiteral("ZenchiiActionButton_general"));
    CHECK(page.Entry(QStringLiteral("missing")) == nullptr);
}

TEST_CASE("Zenchii page frame exposes its content region", "[zenchii][product]") {
    ProductTestApp();

    Zenchii::Product::ProductPage page(QStringLiteral("Title"), QStringLiteral("Description"));
    auto* const description =
        page.findChild<QLabel*>(QStringLiteral("ZenchiiPageDescription"));
    REQUIRE(description != nullptr);
    CHECK(description->text() == QStringLiteral("Description"));

    page.SetDescription(QStringLiteral("Updated"));
    CHECK(description->text() == QStringLiteral("Updated"));

    auto* const action = page.AddAction(QStringLiteral("Action"));
    REQUIRE(action != nullptr);
    CHECK(action->text() == QStringLiteral("Action"));
}
