// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-License-Identifier: GPL-2.0-or-later

#include <QIcon>
#include "ui_aboutdialog.h"
#include "lichii/about_dialog.h"
#include "zenchii/design/tokens.h"

AboutDialog::AboutDialog(QWidget* parent)
    : QDialog(parent), ui{std::make_unique<Ui::AboutDialog>()} {
    using namespace Zenchii::Design;

    ui->setupUi(this);
    const QIcon zenchii_logo = QIcon(QStringLiteral(":/img/zenchii-mark.png"));
    if (!zenchii_logo.isNull()) {
        ui->labelLogo->setPixmap(zenchii_logo.pixmap(112));
    }
    ui->labelWordmark->setPixmap(
        QIcon(QStringLiteral(":/img/zenchii-wordmark.png")).pixmap(180, 60));
    ui->labelWordmark->setAccessibleName(QStringLiteral("Zenchii"));
    ui->verticalLayout_3->setContentsMargins(32, 28, 32, 20);
    ui->horizontalLayout->setSpacing(32);
    ui->verticalLayout->setSpacing(10);
    ui->labelBuildInfo->setText(
        ui->labelBuildInfo->text()
            .arg(QString::fromUtf8(Brand::title.data(), static_cast<int>(Brand::title.size())),
                 QString::fromUtf8(Brand::edition.data(),
                                   static_cast<int>(Brand::edition.size()))));
}

AboutDialog::~AboutDialog() = default;
