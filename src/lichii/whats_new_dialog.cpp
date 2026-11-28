// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <charconv>
#include <functional>
#include <limits>
#include <optional>
#include <utility>
#include <QDesktopServices>
#include <QFile>
#include <QGridLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include "lichii/whats_new_dialog.h"

QString WhatsNewDialog::releases_path = QStringLiteral(":/whats-new/releases.json");
QString WhatsNewDialog::pending_path = QStringLiteral(":/whats-new/next.json");

void WhatsNewDialog::SetNotesPathsForTesting(const QString& releases, const QString& pending) {
    releases_path = releases;
    pending_path = pending;
}

namespace {

constexpr auto app_icon = ":/img/zenchii-mark.png";

// What's New keys must stay in the same u32 space as last_seen_release, but
// JSON "build" is read with QJsonValue::toInt(), so semver keys are bounded to
// its positive int range.
constexpr quint32 semver_major_scale = 1'000'000;
constexpr quint32 semver_minor_scale = 1'000;
constexpr quint32 semver_max_subcomponent = 999;
constexpr quint32 semver_max_key = static_cast<quint32>(std::numeric_limits<int>::max());

std::optional<quint32> ParseDecimalComponent(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }

    quint32 value = 0;
    for (const char character : text) {
        if (character < '0' || character > '9') {
            return std::nullopt;
        }
        const quint32 digit = static_cast<quint32>(character - '0');
        if (value > (std::numeric_limits<quint32>::max() - digit) / 10) {
            return std::nullopt;
        }
        value = value * 10 + digit;
    }
    return value;
}

bool HasLeadingZero(std::string_view text) {
    return text.size() > 1 && text.front() == '0';
}

std::optional<quint32> EncodeSemVerTag(std::string_view tag) {
    if (!tag.starts_with('v')) {
        return std::nullopt;
    }

    const auto first_dot = tag.find('.');
    if (first_dot == std::string_view::npos || first_dot == 1) {
        return std::nullopt;
    }
    const auto second_dot = tag.find('.', first_dot + 1);
    if (second_dot == std::string_view::npos || second_dot == first_dot + 1 ||
        second_dot + 1 == tag.size()) {
        return std::nullopt;
    }

    const auto major_text = tag.substr(1, first_dot - 1);
    const auto minor_text = tag.substr(first_dot + 1, second_dot - first_dot - 1);
    const auto patch_text = tag.substr(second_dot + 1);
    if (HasLeadingZero(major_text) || HasLeadingZero(minor_text) || HasLeadingZero(patch_text)) {
        return std::nullopt;
    }

    const auto major = ParseDecimalComponent(major_text);
    const auto minor = ParseDecimalComponent(minor_text);
    const auto patch = ParseDecimalComponent(patch_text);
    if (!major || !minor || !patch || *minor > semver_max_subcomponent ||
        *patch > semver_max_subcomponent) {
        return std::nullopt;
    }

    // 0.0.x is not a published Zenchii release line. Reject it instead of
    // colliding with the legacy build IDs used by the 0.1.0 inventory.
    if (*major == 0 && *minor == 0) {
        return std::nullopt;
    }
    // Published v0.1.0 used the legacy build ID 1. Keep that value so existing
    // last_seen_release=1 configurations do not receive the old notes again.
    if (*major == 0 && *minor == 1 && *patch == 0) {
        return 1;
    }

    const quint64 encoded = static_cast<quint64>(*major) * semver_major_scale +
                            static_cast<quint64>(*minor) * semver_minor_scale + *patch;
    if (encoded == 0 || encoded > semver_max_key) {
        return std::nullopt;
    }
    return static_cast<quint32>(encoded);
}

QLabel* Label(const QString& text, int size, bool bold = false) {
    auto* const label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    QFont font = label->font();
    font.setPixelSize(size);
    font.setBold(bold);
    label->setFont(font);
    return label;
}

QJsonDocument ReadNotes(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QJsonDocument::fromJson(file.readAll());
}

QWidget* Highlight(const QString& icon, const QString& title, const QString& text, bool lead) {
    auto* const row = new QWidget;
    row->setObjectName(QStringLiteral("WhatsNewItem"));
    row->setProperty("lead", lead);
    row->setAttribute(Qt::WA_StyledBackground);
    row->setMinimumHeight(76);

    auto* const layout = new QHBoxLayout(row);
    const int vertical_padding = lead ? 12 : 8;
    layout->setContentsMargins(12, vertical_padding, 12, vertical_padding);
    layout->setSpacing(13);

    auto* const badge = new QLabel;
    badge->setObjectName(QStringLiteral("WhatsNewBadge"));
    badge->setFixedSize(40, 40);
    badge->setAlignment(Qt::AlignCenter);
    QIcon glyph(QStringLiteral(":/lichii/icons/menu_%1.png").arg(icon));
    QPixmap pixmap = glyph.pixmap(QSize(22, 22), row->devicePixelRatioF());
    if (pixmap.isNull()) {
        pixmap = QIcon(QStringLiteral(":/lichii/icons/menu_sparkles.png"))
                     .pixmap(QSize(22, 22), row->devicePixelRatioF());
    }
    if (!pixmap.isNull() && row->palette().color(QPalette::Window).lightness() > 127) {
        QPainter painter(&pixmap);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(QRectF(QPointF{}, pixmap.deviceIndependentSize()),
                         QColor{0x65, 0x65, 0x65});
    }
    badge->setPixmap(pixmap);
    layout->addWidget(badge, 0, Qt::AlignTop);

    auto* const copy = new QVBoxLayout;
    copy->setSpacing(3);
    auto* const heading = Label(title, 17, true);
    heading->setWordWrap(true);
    copy->addWidget(heading);
    auto* const body = Label(text, 15);
    body->setObjectName(QStringLiteral("WhatsNewText"));
    body->setWordWrap(true);
    copy->addWidget(body);
    copy->addStretch();
    layout->addLayout(copy, 1);
    return row;
}

QToolButton* NavigationButton(const QString& name, const QString& icon) {
    auto* const button = new QToolButton;
    button->setAccessibleName(name);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setIcon(QIcon(icon));
    button->setIconSize(QSize(16, 16));
    button->setMinimumHeight(30);
    QFont font = button->font();
    font.setPixelSize(14);
    font.setBold(true);
    button->setFont(font);
    return button;
}

} // namespace

quint32 WhatsNewDialog::ParseBuildTag(std::string_view tag) {
    if (tag.starts_with("build-")) {
        tag.remove_prefix(6);
        quint32 build{};
        const auto [end, error] = std::from_chars(tag.data(), tag.data() + tag.size(), build);
        return error == std::errc{} && end == tag.data() + tag.size() ? build : 0;
    }

    const auto semver = EncodeSemVerTag(tag);
    return semver.value_or(0);
}

WhatsNewDialog::StartupAction WhatsNewDialog::OnStartup(quint32 build, quint32 last_seen,
                                                        bool first_start, bool launching_content,
                                                        bool include_pending) {
    if (!build || build == last_seen) {
        return StartupAction::None;
    }
    if (first_start || LoadReleases(build, {}, include_pending).first().build != build) {
        return StartupAction::Remember;
    }
    return launching_content ? StartupAction::None : StartupAction::Show;
}

QList<WhatsNewDialog::Release> WhatsNewDialog::LoadReleases(quint32 build, QDate date,
                                                            bool include_pending) {
    const auto version_from = [](const QJsonObject& object) {
        return object.value(QStringLiteral("version")).toString().trimmed();
    };
    const auto read = [](const QJsonObject& object, quint32 number, QDate release_date,
                         QString version) {
        Release release{number,
                        std::move(version),
                        release_date,
                        object.value(QStringLiteral("summary")).toString(),
                        {}};
        for (const auto& item : object.value(QStringLiteral("changes")).toArray()) {
            const auto change = item.toObject();
            auto title = change.value(QStringLiteral("title")).toString().trimmed();
            auto body = change.value(QStringLiteral("body")).toString().trimmed();
            if (!title.isEmpty() && !body.isEmpty()) {
                release.changes.append({change.value(QStringLiteral("icon")).toString(),
                                        std::move(title), std::move(body)});
            }
        }
        return release;
    };

    QList<Release> result;
    for (const auto& item : ReadNotes(releases_path).array()) {
        const auto object = item.toObject();
        const auto number = object.value(QStringLiteral("build")).toInt();
        const auto release_date =
            QDate::fromString(object.value(QStringLiteral("date")).toString(), Qt::ISODate);
        if (number <= 0 || !release_date.isValid() || (build && quint32(number) > build)) {
            continue;
        }
        auto version = version_from(object);
        if (!version.isEmpty() && ParseBuildTag(version.toStdString()) != quint32(number)) {
            version.clear();
        }
        auto release = read(object, quint32(number), release_date, std::move(version));
        if (!release.changes.isEmpty()) {
            result.append(std::move(release));
        }
    }
    std::ranges::sort(result, std::greater{}, &Release::build);
    if (result.isEmpty() || result.first().build != build) {
        const bool preview = !build || !include_pending;
        const auto pending_object = ReadNotes(pending_path).object();
        auto pending = read(pending_object, preview ? 0 : build, preview ? QDate{} : date,
                            version_from(pending_object));
        pending.preview = preview;
        if (!pending.changes.isEmpty()) {
            result.prepend(std::move(pending));
        }
    }
    if (result.isEmpty()) {
        result.append(Release{});
    }
    return result;
}

WhatsNewDialog::WhatsNewDialog(quint32 build, QDate build_date, bool include_pending,
                               QWidget* parent)
    : QDialog(parent), releases(LoadReleases(build, build_date, include_pending)) {
    setObjectName(QStringLiteral("WhatsNewDialog"));
    setWindowTitle(tr("What's New in Zenchii"));
    const QIcon icon(QString::fromLatin1(app_icon));
    setWindowIcon(icon);
    resize(600, 740);

    auto* const root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* const content = new QWidget;
    auto* const content_layout = new QVBoxLayout(content);
    content_layout->setContentsMargins(18, 32, 18, 20);
    content_layout->setSpacing(0);
    scroll->setWidget(content);
    root->addWidget(scroll, 1);

    auto* const header = new QVBoxLayout;
    header->setContentsMargins(12, 0, 12, 20);
    header->setSpacing(8);

    auto* const intro = new QHBoxLayout;
    intro->setSpacing(12);
    auto* const labels = new QVBoxLayout;
    labels->setSpacing(7);
    auto* const release_line = new QHBoxLayout;
    release_line->setSpacing(6);
    auto* const logo = new QLabel;
    logo->setPixmap(icon.pixmap(QSize(19, 19), devicePixelRatioF()));
    release_line->addWidget(logo, 0, Qt::AlignTop);
    metadata = Label({}, 14, true);
    metadata->setObjectName(QStringLiteral("WhatsNewMetadata"));
    metadata->setWordWrap(true);
    release_line->addWidget(metadata, 1);
    labels->addLayout(release_line);
    auto* const title = Label(tr("What's new"), 48, true);
    title->setWordWrap(true);
    labels->addWidget(title);
    intro->addLayout(labels, 1);
    auto* const wordmark = new QLabel;
    wordmark->setPixmap(QIcon(QStringLiteral(":/img/zenchii-wordmark.png"))
                            .pixmap(QSize(120, 40), devicePixelRatioF()));
    intro->addWidget(wordmark, 0, Qt::AlignTop);
    header->addLayout(intro);

    summary = Label({}, 16);
    summary->setObjectName(QStringLiteral("WhatsNewText"));
    summary->setWordWrap(true);
    header->addWidget(summary);
    content_layout->addLayout(header);

    highlights = new QVBoxLayout;
    highlights->setSpacing(4);
    content_layout->addLayout(highlights);
    content_layout->addStretch(1);

    auto* const footer = new QWidget;
    footer->setObjectName(QStringLiteral("WhatsNewFooter"));
    footer->setAttribute(Qt::WA_StyledBackground);
    auto* const controls = new QVBoxLayout(footer);
    controls->setContentsMargins(30, 14, 30, 16);
    controls->setSpacing(8);
    auto* const got_it = new QPushButton(tr("Got it"));
    got_it->setObjectName(QStringLiteral("WhatsNewDone"));
    QFont button_font = got_it->font();
    button_font.setPixelSize(15);
    got_it->setFont(button_font);
    got_it->setFixedHeight(44);
    got_it->setDefault(true);
    connect(got_it, &QPushButton::clicked, this, &QDialog::accept);
    controls->addWidget(got_it);

    auto* const history = new QGridLayout;
    history->setContentsMargins(0, 0, 0, 0);
    history->setHorizontalSpacing(4);
    for (int i = 0; i < 3; ++i) {
        history->setColumnStretch(i, 1);
    }
    previous =
        NavigationButton(tr("Previous release"), QStringLiteral(":/lichii/icons/chevron_left.png"));
    previous->setObjectName(QStringLiteral("WhatsNewPrevious"));
    connect(previous, &QToolButton::clicked, this, [this] { ShowRelease(current_index + 1); });
    history->addWidget(previous, 0, 0, Qt::AlignLeading);

    auto* const archive = NavigationButton(tr("All releases on GitHub"),
                                           QStringLiteral(":/lichii/icons/menu_link.png"));
    archive->setObjectName(QStringLiteral("WhatsNewArchive"));
    archive->setText(tr("All releases"));
    archive->setLayoutDirection(layoutDirection() == Qt::LeftToRight ? Qt::RightToLeft
                                                                     : Qt::LeftToRight);
    connect(archive, &QToolButton::clicked, this, [] {
        QDesktopServices::openUrl(
            QUrl(QStringLiteral("https://github.com/zenchii-dev/Zenchii/releases")));
    });
    history->addWidget(archive, 0, 1, Qt::AlignHCenter);

    next = NavigationButton(tr("Next release"), QStringLiteral(":/lichii/icons/chevron_right.png"));
    next->setObjectName(QStringLiteral("WhatsNewNext"));
    next->setText(tr("Next"));
    next->setLayoutDirection(archive->layoutDirection());
    connect(next, &QToolButton::clicked, this, [this] { ShowRelease(current_index - 1); });
    history->addWidget(next, 0, 2,
                       (isRightToLeft() ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignAbsolute);
    controls->addLayout(history);
    root->addWidget(footer);

    ShowRelease(0);
    got_it->setFocus();
}

void WhatsNewDialog::ShowRelease(qsizetype index) {
    if (index < 0 || index >= releases.size()) {
        return;
    }
    current_index = index;
    const auto& release = releases[index];
    const auto label = !release.version.isEmpty()
                           ? tr("Zenchii %1").arg(release.version)
                           : release.build ? tr("Zenchii build %1").arg(release.build)
                                           : tr("Zenchii 0.2.0");
    metadata->setText(
        release.preview ? tr("Coming in the next release (preview)")
        : release.date.isValid()
            ? tr("%1 · %2").arg(label,
                                locale().toString(release.date, QStringLiteral("MMM d, yyyy")))
            : label);
    summary->setText(release.changes.isEmpty() ? tr("No release highlights were bundled.")
                                               : release.summary);

    while (auto* const item = highlights->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (qsizetype i = 0; i < release.changes.size(); ++i) {
        const auto& change = release.changes[i];
        highlights->addWidget(Highlight(change.icon, change.title, change.body, i == 0));
    }
    scroll->verticalScrollBar()->setValue(0);
    previous->setEnabled(index + 1 < releases.size());
    if (previous->isEnabled()) {
        const auto& previous_release = releases[index + 1];
        previous->setText(previous_release.version.isEmpty()
                              ? tr("Build %1").arg(previous_release.build)
                              : previous_release.version);
    } else {
        previous->setText(tr("Previous"));
    }
    next->setEnabled(index > 0);
}
