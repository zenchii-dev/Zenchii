// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <filesystem>
#include <fstream>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QRadioButton>
#include <QStandardPaths>
#include <qdesktopservices.h>
#include "common/logging.h"
#include "common/scm_rev.h"
#include "frontend_common/update/download.h"
#include "frontend_common/update/journal.h"
#include "frontend_common/update_installer.h"
#include "qt_common/abstract/frontend.h"
#include "qt_common/abstract/progress.h"
#ifdef _WIN32
#include "qt_common/util/compress.h"
#endif
#include "ui_update_dialog.h"
#include "update_dialog.h"

#include <QDesktopServices>

#undef GetSaveFileName

UpdateDialog::UpdateDialog(const UpdateChecker::VerifiedUpdate& update, QWidget* parent)
    : QDialog(parent), ui(new Ui::UpdateDialog), m_update(update), m_asset(update.asset) {
    ui->setupUi(this);

    const auto& release = m_update.release;
    ui->version->setText(
        tr("%1 is available for download.").arg(QString::fromStdString(release.title)));
    ui->url->setText(
        tr("<a href=\"%1\">View on GitHub</a>").arg(QString::fromStdString(release.html_url)));

    std::string text{release.body};
    if (auto pos = text.find("# Packages"); pos != std::string::npos) {
        text = text.substr(0, pos);
    }

    ui->body->setMarkdown(QString::fromStdString(text));

    ui->buttonBox->button(QDialogButtonBox::No)->setText(tr("Remind Me Later"));
    auto* skip = ui->buttonBox->addButton(tr("Skip This Version"), QDialogButtonBox::ActionRole);
    connect(skip, &QPushButton::clicked, this, [this] { done(SkipVersion); });

    // Signed manifest already selected the exact asset; do not allow alternate unsigned assets.
    ui->groupBox->setHidden(true);
    connect(this, &QDialog::accepted, this, &UpdateDialog::Download);
}

UpdateDialog::~UpdateDialog() {
    delete ui;
}

void UpdateDialog::Restart(QWidget* window, const QString& target) {
    auto environment = QProcessEnvironment::systemEnvironment();
    const auto app_dir = environment.value(QStringLiteral("APPDIR"));
    if (!app_dir.isEmpty()) {
        for (const auto& key : environment.keys()) {
            const auto value = environment.value(key);
            if (!value.contains(app_dir)) {
                continue;
            }
            const auto stripped = UpdateInstaller::StripPathListEntries(value.toStdString(),
                                                                        app_dir.toStdString());
            if (stripped.empty()) {
                environment.remove(key);
            } else {
                environment.insert(key, QString::fromStdString(stripped));
            }
        }
    }
    for (const auto& key : {"APPDIR", "APPIMAGE", "ARGV0", "OWD"}) {
        environment.remove(QString::fromLatin1(key));
    }

    // Wait for this process to exit, so the new one reads the settings this one writes on close.
    QProcess process;
    process.setProgram(QStringLiteral("/bin/sh"));
    process.setArguments(
        {QStringLiteral("-c"),
         QStringLiteral("i=0; while kill -0 \"$1\" 2>/dev/null && [ \"$i\" -lt 1500 ]; do "
                        "sleep 0.2; i=$((i+1)); done; kill -0 \"$1\" 2>/dev/null && exit 0; "
                        "exec \"$2\""),
         QStringLiteral("sh"), QString::number(QCoreApplication::applicationPid()), target});
    process.setProcessEnvironment(environment);
    if (!process.startDetached()) {
        LOG_ERROR(Frontend, "Could not start the restart helper for {}", target.toStdString());
        QtCommon::Frontend::Critical(tr("Failed to restart"),
                                     tr("Please start %1 again yourself.").arg(target));
        return;
    }
    if (window) {
        QMetaObject::invokeMethod(window, &QWidget::close, Qt::QueuedConnection);
    }
}

#ifdef _WIN32
bool UpdateDialog::LaunchRollback(QWidget* window) {
    const QString helper =
        QCoreApplication::applicationDirPath() + QStringLiteral("/zenchii-updater.exe");
    const QString copy = QDir::temp().filePath(
        QStringLiteral("zenchii-updater-rollback-%1.exe").arg(QCoreApplication::applicationPid()));
    QFile::remove(copy);
    if (!QFile::copy(helper, copy)) {
        QtCommon::Frontend::Critical(tr("Failed to restore"),
                                     tr("Could not start the updater helper for rollback."));
        return false;
    }
    const auto install_dir = QCoreApplication::applicationDirPath();
    const auto native = [](const QString& path) { return QDir::toNativeSeparators(path); };
    QStringList args{QString::number(QCoreApplication::applicationPid()), native(install_dir),
                     native(install_dir), native(QCoreApplication::applicationFilePath())};
    args << QStringLiteral("--rollback");
    if (!QProcess::startDetached(copy, args)) {
        QtCommon::Frontend::Critical(tr("Failed to restore"),
                                     tr("Could not start the updater helper for rollback."));
        return false;
    }
    if (window) QMetaObject::invokeMethod(window, &QWidget::close, Qt::QueuedConnection);
    return true;
}

bool UpdateDialog::LaunchInstaller(QWidget* window, const QString& staging,
                                   const UpdateChecker::VerifiedUpdate& update,
                                   const QStringList& extra_args) {
    // The helper runs from a copy, because the installed one is replaced along with everything else.
    const QString helper =
        QCoreApplication::applicationDirPath() + QStringLiteral("/zenchii-updater.exe");
    const QString copy = QDir::temp().filePath(
        QStringLiteral("zenchii-updater-%1.exe").arg(QCoreApplication::applicationPid()));
    QFile::remove(copy);
    if (!QFile::copy(helper, copy)) {
        LOG_ERROR(Frontend, "Could not copy the installer helper {}", helper.toStdString());
        QtCommon::Frontend::Critical(tr("Failed to install the update"),
                                     tr("Could not start the update installer."));
        return false;
    }

    const auto install_dir = QCoreApplication::applicationDirPath();
    const auto native = [](const QString& path) { return QDir::toNativeSeparators(path); };
    QStringList args{QString::number(QCoreApplication::applicationPid()), native(staging),
                     native(install_dir), native(QCoreApplication::applicationFilePath())};
    args << QStringLiteral("--txn") << QString::fromStdString(UpdateInstaller::MakeTransactionId());
    args << QStringLiteral("--target") << QString::fromStdString(update.manifest.version);
    args << QStringLiteral("--previous") << QString::fromUtf8(Common::g_build_version);
    args << QStringLiteral("--channel") << QString::fromStdString(update.manifest.channel);
    args << QStringLiteral("--asset") << QString::fromStdString(update.manifest.asset.name);
    args << QStringLiteral("--asset-size") << QString::number(update.manifest.asset.size);
    args << QStringLiteral("--asset-sha256") << QString::fromStdString(update.manifest.asset.sha256_hex);
    args.append(extra_args);
    if (!QProcess::startDetached(copy, args)) {
        LOG_ERROR(Frontend, "Could not start the installer helper {}", copy.toStdString());
        QtCommon::Frontend::Critical(tr("Failed to install the update"),
                                     tr("Could not start the update installer."));
        return false;
    }
    if (window) {
        QMetaObject::invokeMethod(window, &QWidget::close, Qt::QueuedConnection);
    }
    return true;
}
#endif

void UpdateDialog::Download() {
#ifdef _WIN32
    if (m_asset.filename.ends_with(".zip")) {
        const std::filesystem::path exe{QCoreApplication::applicationFilePath().toStdWString()};
        const auto helper = QCoreApplication::applicationDirPath() + QStringLiteral("/zenchii-updater.exe");
        if (UpdateInstaller::CanReplace(exe) && QFile::exists(helper)) {
            InstallOnRestart(exe);
            return;
        }
    }
#endif
#ifdef __linux__
    if (Common::Net::CurrentLinuxPackage() == Common::Net::LinuxPackage::AppImage &&
        m_asset.filename.ends_with(".AppImage")) {
        const std::filesystem::path target{qEnvironmentVariable("APPIMAGE").toStdString()};
        if (UpdateInstaller::CanReplace(target)) {
            InstallInPlace(target);
            return;
        }
    }
#endif

    // The application folder is read-only inside an AppImage and is the app bundle on macOS.
    auto default_dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (default_dir.isEmpty()) {
        default_dir = QDir::homePath();
    }

    const auto filename = QtCommon::Frontend::GetSaveFileName(
        tr("New Version Location"),
        default_dir % QStringLiteral("/") % QString::fromStdString(m_asset.filename),
        tr("All Files (*.*)"));

    if (filename.isEmpty() || !DownloadTo(filename))
        return;

    // Download is complete. User may choose to open in the file manager.
    auto button =
        QtCommon::Frontend::Question(tr("Download Complete"),
                                     tr("Successfully downloaded %1. Would you like to open it?")
                                         .arg(QString::fromStdString(m_asset.filename)),
                                     QtCommon::Frontend::Yes | QtCommon::Frontend::No);

    if (button == QtCommon::Frontend::Yes) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(filename));
    }
}

void UpdateDialog::InstallInPlace(const std::filesystem::path& target) {
    const UpdateInstaller::Lock lock{UpdateInstaller::LockPath(target)};
    if (!lock.Held()) {
        QtCommon::Frontend::Critical(tr("Failed to install the update"),
                                     tr("Another Zenchii window is already updating this "
                                        "installation."));
        return;
    }

    const auto staged = UpdateInstaller::StagedPath(target);
    if (!DownloadTo(QString::fromStdString(staged.string()))) {
        return;
    }

    std::error_code ec;
    if (!UpdateInstaller::Swap(staged, target, ec)) {
        LOG_ERROR(Frontend, "Could not replace {}: {}", target.string(), ec.message());
        std::filesystem::remove(staged, ec);
        QtCommon::Frontend::Critical(
            tr("Failed to install the update"),
            tr("Could not replace %1. Your installation was not changed.")
                .arg(QString::fromStdString(target.string())));
        return;
    }

    LOG_INFO(Frontend, "Installed {} over {}", m_asset.filename, target.string());
    const auto button = QtCommon::Frontend::Question(
        tr("Update Installed"),
        tr("The new version is installed. The previous version is kept as %1.\n\nRestart now?")
            .arg(QString::fromStdString(UpdateInstaller::PreviousPath(target).string())),
        QtCommon::Frontend::Yes | QtCommon::Frontend::No);
    if (button == QtCommon::Frontend::Yes) {
        Restart(parentWidget(), QString::fromStdString(target.string()));
    }
}

#ifdef _WIN32
void UpdateDialog::InstallOnRestart(const std::filesystem::path& exe) {
    const auto install_dir = exe.parent_path();
    const auto staging = install_dir / ".update-staging";
    const auto archive = install_dir / ".update-download.zip";
    const auto cleanup = [&] {
        std::error_code ec;
        std::filesystem::remove_all(staging, ec);
        std::filesystem::remove(archive, ec);
    };
    const auto fail = [&](const QString& text) {
        cleanup();
        QtCommon::Frontend::Critical(tr("Failed to install the update"), text);
    };

    cleanup();
    std::error_code ec;
    std::filesystem::create_directories(staging, ec);
    if (ec) {
        fail(tr("Could not create a folder for the update."));
        return;
    }
    if (!DownloadTo(QString::fromStdWString(archive.wstring()))) {
        cleanup();
        return;
    }

    // Persist exact signed metadata for independent updater verification.
    {
        auto write_file = [](const std::filesystem::path& p, const std::vector<u8>& bytes) -> bool {
            std::ofstream out(p, std::ios::binary | std::ios::trunc);
            if (!out) return false;
            if (!bytes.empty()) out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            return out.good();
        };
        if (!write_file(staging / "manifest.json", m_update.manifest_bytes) ||
            !write_file(staging / "manifest.json.sig", m_update.manifest_signature) ||
            !write_file(staging / "trust-store.json", m_update.trust_store_bytes) ||
            !write_file(staging / "trust-store.json.sig", m_update.trust_store_signature)) {
            fail(tr("Could not write verified update metadata."));
            return;
        }
    }

    // Security: do not unpack with legacy Qt Compress in the signed update path.
    // The independent updater verifies manifest/signature/trust, archive hash/size,
    // manifest file inventory, and performs secure ZIP extraction with containment checks.
    if (!std::filesystem::exists(archive, ec)) {
        fail(tr("The downloaded update archive is missing."));
        return;
    }

    const auto button = QtCommon::Frontend::Question(
        tr("Update Ready"),
        tr("Zenchii will close, verify and install the update, then start again. The previous "
           "version is kept, and your settings and data are not changed.\n\nRestart now?"),
        QtCommon::Frontend::Yes | QtCommon::Frontend::No);
    QStringList extra_args;
    extra_args << QStringLiteral("--archive") << QString::fromStdWString(archive.wstring());
    if (button != QtCommon::Frontend::Yes ||
        !LaunchInstaller(parentWidget(), QString::fromStdWString(staging.wstring()), m_update, extra_args)) {
        cleanup();
    }
}
#endif

bool UpdateDialog::DownloadTo(const QString& filename) {
    auto progress =
        QtCommon::Frontend::newProgressDialog(tr("Downloading..."), tr("Cancel"), 0, 100);
    progress->show();
    QGuiApplication::processEvents();

    const auto result = UpdateDownload::DownloadVerified(
        m_asset.url, m_asset.path, filename.toStdString(), m_update.manifest.asset.size,
        m_update.manifest.asset.sha256_hex,
        [&](std::size_t processed, std::size_t total) {
            QGuiApplication::processEvents();
            if (total != 0) {
                progress->setValue(static_cast<int>((processed * 100) / total));
            }
            return !progress->wasCanceled();
        });
    progress->close();

    if (result.ok) {
        return true;
    }

    LOG_WARNING(Frontend, "Verified download failed: {}", result.error);
    if (result.error.find("verification") != std::string::npos) {
        QtCommon::Frontend::Critical(
            tr("Download failed verification"),
            tr("The downloaded file does not match the signed update manifest, so it was "
               "discarded. The update was not installed."));
    } else {
        QtCommon::Frontend::Critical(tr("Failed to download file"),
                                     tr("Could not download %1: %2")
                                         .arg(QString::fromStdString(m_asset.filename),
                                              QString::fromStdString(result.error)));
    }
    return false;
}
