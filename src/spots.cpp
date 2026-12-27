// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "spots.h"
#include "drives.h"
#include "conversions.h"
#include <QDir>
#include <QFile>
#include <QHash>
#include <QStandardPaths>
#include <cmath>
#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {
struct PersonalFolder { QStandardPaths::StandardLocation kde; const char *character; const char *label; const char *icon; };
constexpr PersonalFolder personalFolder[] = {
    {QStandardPaths::HomeLocation, "home", QT_TRANSLATE_NOOP("Spots", "Home"), "user-home"},
    {QStandardPaths::DesktopLocation, "area", QT_TRANSLATE_NOOP("Spots", "Desktop"), "user-desktop"},
    {QStandardPaths::DocumentsLocation, "doc", QT_TRANSLATE_NOOP("Spots", "Documents"), "folder-documents"},
    {QStandardPaths::DownloadLocation, "downloads", QT_TRANSLATE_NOOP("Spots", "Downloads"), "folder-download"},
    {QStandardPaths::MusicLocation, "music", QT_TRANSLATE_NOOP("Spots", "Music"), "folder-music"},
    {QStandardPaths::PicturesLocation, "picture", QT_TRANSLATE_NOOP("Spots", "Pictures"), "folder-pictures"},
    {QStandardPaths::MoviesLocation, "video", QT_TRANSLATE_NOOP("Spots", "Videos"), "folder-videos"},
};
QByteArray spot(QStandardPaths::StandardLocation l) { return QFile::encodeName(QDir::cleanPath(QStandardPaths::writableLocation(l))); }
}

Spots::Spots(Drives *drives, QObject *parent) : QObject(parent), m_drives(drives)
{
    connect(m_drives, &Drives::changed, this, &Spots::load);
    connect(m_drives, &Drives::ready, this, &Spots::open_up);
    connect(m_drives, &Drives::ejecting, this, &Spots::ejecting);
    m_threads.setMaxThreadCount(1);
    m_fd = ::open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC);
    if (m_fd >= 0)
        connect(new QSocketNotifier(m_fd, QSocketNotifier::Exception, this), &QSocketNotifier::activated, this, &Spots::load);
    load();
}
Spots::~Spots()
{
    if (m_fd >= 0)
        ::close(m_fd);
}

void Spots::attach(int spot) { m_drives->open_up(m_spots.value(spot).toMap()[u"disk"_s].toString()); }
void Spots::eject(int spot) { m_drives->eject(m_spots.value(spot).toMap()[u"disk"_s].toString()); }

QString Spots::folderIcon(const QByteArray &path)
{
    static const QHash<QByteArray, QString> icons = [] {
        QHash<QByteArray, QString> h;
        for (const auto &o : personalFolder)
            if (const auto c = spot(o.kde); !h.contains(c))
                h.insert(c, QString::fromLatin1(o.icon));
        return h;
    }();
    return icons.value(path);
}

void Spots::load()
{
    // A disconnected network disk may delay replies, so not in the GUI thread
    m_threads.start([this, external = m_drives->list()] {
        QVariantList v;
        const auto add = [&](const QByteArray &c, const QString &label, const char *character, bool separated) { v << QVariantMap{{u"path"_s, c}, {u"label"_s, label}, {u"character"_s, QString::fromLatin1(character)}, {u"separated"_s, separated}}; };
        const auto home = spot(QStandardPaths::HomeLocation);
        for (const auto &o : personalFolder)
            if (const auto c = spot(o.kde); o.kde == QStandardPaths::HomeLocation || (c != home && QFile::exists(QFile::decodeName(c))))
                add(c, tr(o.label), o.character, false);
        add(TrashPath, tr("Trash"), "trash", false);
        bool first = true;
        for (const auto &d : core::drives()) {
            // Disks knows flash drives better: named even when unmounted and ejectable
            if (std::any_of(external.cbegin(), external.cend(), [&](const QVariant &f) { return f.toMap()[u"path"_s].toByteArray() == bytes(d.path); }))
                continue;
            add(bytes(d.path), d.system ? tr("System") : text(d.label), "disk", first);
            if (auto m = v.last().toMap(); d.total > 0) {
                m[u"used"_s] = std::round(100.0 * double(d.total - qMin(d.is_vacant, d.total)) / double(d.total)) / 100;
                m[u"vacant"_s] = sizeText(d.is_vacant);
                v.last() = m;
            }
            first = false;
        }
        for (const auto &f : external) {
            const auto m = f.toMap();
            v << QVariantMap{{u"path"_s, m[u"path"_s]}, {u"label"_s, m[u"label"_s]}, {u"character"_s, u"flashDrive"_s}, {u"separated"_s, false}, {u"disk"_s, m[u"id"_s]}, {u"working"_s, m[u"working"_s]}};
        }
        QMetaObject::invokeMethod(this, [this, v] { if (v != m_spots) { m_spots = v; Q_EMIT changed(); } }, Qt::QueuedConnection);
    });
}
