// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

#include "lichii/whats_new_dialog.h"

class WhatsNewTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void startup();
    void navigateAndDismiss();
    void onlyShowSelectedNotes();
    void semverVersioning();

private:
    QTemporaryDir notes_dir;
};

void WhatsNewTest::initTestCase() {
    QVERIFY(notes_dir.isValid());

    const auto write = [this](const char* name, const QByteArray& contents) {
        QFile file(notes_dir.filePath(QString::fromLatin1(name)));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(contents), contents.size());
        file.close();
    };

    write("releases.json", R"([
      {"build":316,"date":"2026-09-01","summary":"Fixture notes 316","changes":[
        {"icon":"apps","title":"Fixture 316","body":"Dialog navigation fixture."}]},
      {"build":341,"date":"2026-10-01","summary":"Fixture notes 341","changes":[
        {"icon":"apps","title":"Fixture 341","body":"Dialog navigation fixture."}]},
      {"build":4000000000,"date":"2026-11-20","summary":"Fixture notes","changes":[
        {"icon":"apps","title":"Fixture current","body":"Dialog navigation fixture."},
        {"icon":"cpu","title":"Fixture detail","body":"Scrollable fixture content."}]}
    ])");
    write("next.json", R"({
      "summary":"Pending fixture notes",
      "changes":[{"icon":"apps","title":"Pending fixture","body":"Pending fixture content."}]
    })");

    // Separate fixture: the production inventory keeps v0.1.0 at legacy build 1.
    write("releases-semver.json", R"([
      {"build":1,"version":"v0.1.0","date":"2026-11-27",
       "summary":"Fixture notes v0.1.0","changes":[
        {"icon":"apps","title":"Fixture v0.1.0","body":"Historical fixture content."}]},
      {"build":2000,"version":"v0.2.0","date":"2026-11-28",
       "summary":"Fixture notes v0.2.0","changes":[
        {"icon":"download","title":"Fixture v0.2.0","body":"Semver fixture content."},
        {"icon":"refresh","title":"Fixture detail","body":"Scrollable semver fixture content."}]}
    ])");
    write("next-semver.json", R"({})");

    WhatsNewDialog::SetNotesPathsForTesting(notes_dir.filePath(QStringLiteral("releases.json")),
                                            notes_dir.filePath(QStringLiteral("next.json")));
}

void WhatsNewTest::startup() {
    using Action = WhatsNewDialog::StartupAction;
    QCOMPARE(WhatsNewDialog::ParseBuildTag("build-401"), 401u);
    for (const auto tag :
         {"", "build-", "build-0", "build-+1", "build-42 ", "build-4294967296", "dev-401"}) {
        QCOMPARE(WhatsNewDialog::ParseBuildTag(tag), 0u);
    }
    constexpr auto unpublished = 4000000000u;
    QCOMPARE(WhatsNewDialog::OnStartup(0, 341, false, false, false), Action::None);
    QCOMPARE(WhatsNewDialog::OnStartup(unpublished, 0, true, false, true), Action::Remember);
    QCOMPARE(WhatsNewDialog::OnStartup(unpublished, 0, true, true, true), Action::Remember);
    QCOMPARE(WhatsNewDialog::OnStartup(unpublished, 341, false, true, true), Action::None);
    QCOMPARE(WhatsNewDialog::OnStartup(unpublished, 341, false, false, true), Action::Show);
    QCOMPARE(WhatsNewDialog::OnStartup(unpublished, 341, false, false, false), Action::Remember);
    QCOMPARE(WhatsNewDialog::OnStartup(unpublished, 341, false, true, false), Action::Remember);
    QCOMPARE(WhatsNewDialog::OnStartup(unpublished, unpublished, false, false, false),
             Action::None);
    QCOMPARE(WhatsNewDialog::OnStartup(341, 316, false, false, false), Action::Show);
}

void WhatsNewTest::navigateAndDismiss() {
    WhatsNewDialog dialog(4000000000u, QDate(2026, 11, 20), true, nullptr);
    dialog.resize(490, 400);
    dialog.show();
    QVERIFY(!dialog.isModal());
    QVERIFY(!dialog.windowIcon().pixmap(16).isNull());

    const auto* const metadata = dialog.findChild<QLabel*>(QStringLiteral("WhatsNewMetadata"));
    QVERIFY(metadata);
    const auto current = metadata->text();
    QVERIFY(current.contains(QStringLiteral("4000000000")));
    const auto badges = dialog.findChildren<QLabel*>(QStringLiteral("WhatsNewBadge"));
    QVERIFY(!badges.isEmpty());
    for (const auto* badge : badges) {
        QVERIFY(!badge->pixmap().isNull());
    }

    auto* const prev = dialog.findChild<QToolButton*>(QStringLiteral("WhatsNewPrevious"));
    auto* const next = dialog.findChild<QToolButton*>(QStringLiteral("WhatsNewNext"));
    QVERIFY(prev);
    QVERIFY(next);
    QVERIFY(prev->isEnabled());
    QVERIFY(!next->isEnabled());

    auto* const scroll = dialog.findChild<QScrollArea*>();
    QTRY_VERIFY(scroll->verticalScrollBar()->maximum() > 0);
    scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
    const auto previous_build = prev->text().section(u' ', -1);
    prev->click();
    QCOMPARE(scroll->verticalScrollBar()->value(), 0);
    QVERIFY(metadata->text().contains(previous_build));
    QVERIFY(metadata->text() != current);
    QVERIFY(next->isEnabled());
    next->click();
    QVERIFY(!next->isEnabled());
    QCOMPARE(metadata->text(), current);

    auto* const got_it = dialog.findChild<QPushButton*>(QStringLiteral("WhatsNewDone"));
    QVERIFY(got_it);
    QVERIFY(got_it->isDefault());
    QSignalSpy dismissed(&dialog, &QDialog::accepted);
    got_it->click();
    QCOMPARE(dismissed.count(), 1);
}

void WhatsNewTest::onlyShowSelectedNotes() {
    const QDate build_date(2026, 11, 20);
    const auto badge = QStringLiteral("WhatsNewBadge");
    WhatsNewDialog preview(4000000000u, build_date, false, nullptr);
    QVERIFY(!preview.findChildren<QLabel*>(badge).isEmpty());
    const auto* const metadata = preview.findChild<QLabel*>(QStringLiteral("WhatsNewMetadata"));
    const auto preview_label = QStringLiteral("Coming in the next release (preview)");
    QCOMPARE(metadata->text(), preview_label);
    auto* const previous = preview.findChild<QToolButton*>(QStringLiteral("WhatsNewPrevious"));
    QVERIFY(previous->isEnabled());
    previous->click();
    QVERIFY(metadata->text().startsWith(QStringLiteral("Zenchii build ")));
    preview.findChild<QToolButton*>(QStringLiteral("WhatsNewNext"))->click();
    QCOMPARE(metadata->text(), preview_label);

    WhatsNewDialog archived(316, build_date, true, nullptr);
    QVERIFY(!archived.findChildren<QLabel*>(badge).isEmpty());
    const auto* const archived_metadata =
        archived.findChild<QLabel*>(QStringLiteral("WhatsNewMetadata"));
    QVERIFY(archived_metadata->text().contains(QStringLiteral("316")));
    QVERIFY(!archived.findChild<QToolButton*>(QStringLiteral("WhatsNewNext"))->isEnabled());
}

void WhatsNewTest::semverVersioning() {
    using Action = WhatsNewDialog::StartupAction;

    WhatsNewDialog::SetNotesPathsForTesting(notes_dir.filePath(QStringLiteral("releases-semver.json")),
                                            notes_dir.filePath(QStringLiteral("next-semver.json")));

    constexpr auto v010 = 1u;
    constexpr auto v020 = 2000u;

    // SemVer keys are u32 and ordered; v0.1.0 keeps the historical build ID 1.
    QCOMPARE(WhatsNewDialog::ParseBuildTag("v0.1.0"), v010);
    QCOMPARE(WhatsNewDialog::ParseBuildTag("v0.2.0"), v020);
    QVERIFY(WhatsNewDialog::ParseBuildTag("v0.2.0") >
            WhatsNewDialog::ParseBuildTag("v0.1.0"));

    // The bounded key remains monotonic across patch, minor, and major changes.
    QVERIFY(WhatsNewDialog::ParseBuildTag("v0.2.1") >
            WhatsNewDialog::ParseBuildTag("v0.2.0"));
    QVERIFY(WhatsNewDialog::ParseBuildTag("v0.2.999") >
            WhatsNewDialog::ParseBuildTag("v0.2.1"));
    QVERIFY(WhatsNewDialog::ParseBuildTag("v0.3.0") >
            WhatsNewDialog::ParseBuildTag("v0.2.999"));
    QVERIFY(WhatsNewDialog::ParseBuildTag("v0.10.0") >
            WhatsNewDialog::ParseBuildTag("v0.3.0"));
    QVERIFY(WhatsNewDialog::ParseBuildTag("v1.0.0") >
            WhatsNewDialog::ParseBuildTag("v0.999.999"));
    QCOMPARE(WhatsNewDialog::ParseBuildTag("v2147.483.647"), 2147483647u);

    // Malformed or unsupported versions fail closed instead of producing a key.
    for (const auto tag : {"v0.2", "v0.2.0-rc1", "v0.2.0+meta", "v0.2.0.1", "v0.02.0",
                           "v0.2.1000", "v0.1000.0", "v2148.0.0", "v4295.0.0",
                           "v999999999999999999999.0.0", "V0.2.0", "v0.0.1", "v0.2.0 "}) {
        QCOMPARE(WhatsNewDialog::ParseBuildTag(tag), 0u);
    }

    // Legacy build-N parsing is unchanged.
    QCOMPARE(WhatsNewDialog::ParseBuildTag("build-401"), 401u);
    QCOMPARE(WhatsNewDialog::ParseBuildTag("build-2000"), v020);

    // An existing v0.1.0 user is not shown the old v0.1.0 notification again.
    QCOMPARE(WhatsNewDialog::OnStartup(v010, v010, false, false, true), Action::None);
    // Upgrading v0.1.0 -> v0.2.0 shows the new notes and never the old ones.
    QCOMPARE(WhatsNewDialog::OnStartup(v020, v010, false, false, true), Action::Show);
    QCOMPARE(WhatsNewDialog::OnStartup(v020, v010, false, true, true), Action::None);
    // This is the exact u32 key main_window passes to SaveLastSeenRelease.
    QCOMPARE(WhatsNewDialog::OnStartup(v020, v010, true, false, true), Action::Remember);
    QCOMPARE(WhatsNewDialog::OnStartup(v020, v020, false, false, true), Action::None);
    QCOMPARE(WhatsNewDialog::OnStartup(v020, 0, false, false, false), Action::Show);

    WhatsNewDialog dialog(v020, QDate(2026, 11, 28), true, nullptr);
    dialog.show();
    const auto* const metadata = dialog.findChild<QLabel*>(QStringLiteral("WhatsNewMetadata"));
    QVERIFY(metadata);
    QVERIFY(metadata->text().contains(QStringLiteral("v0.2.0")));
    QVERIFY(!metadata->text().contains(QStringLiteral("build 2000")));
    const auto* const summary = dialog.findChild<QLabel*>(QStringLiteral("WhatsNewText"));
    QVERIFY(summary);
    QVERIFY(summary->text().contains(QStringLiteral("Fixture notes v0.2.0")));

    // Descending order puts v0.2.0 ahead of v0.1.0 in the manual dialog.
    auto* const previous = dialog.findChild<QToolButton*>(QStringLiteral("WhatsNewPrevious"));
    QVERIFY(previous);
    QVERIFY(previous->isEnabled());
    QCOMPARE(previous->text(), QStringLiteral("v0.1.0"));
    previous->click();
    QVERIFY(metadata->text().contains(QStringLiteral("v0.1.0")));
}

QTEST_MAIN(WhatsNewTest)
#include "whats_new.moc"
