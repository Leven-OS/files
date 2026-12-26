// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "selection.h"
#include "folder.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>

using namespace Qt::StringLiterals;

Selection::Selection(Folder *folder, bool is_active, QObject *parent)
    : QObject(parent), m_folder(folder), m_isActive(is_active)
{
    if (!is_active)
        return;
    QFile input;
    if (!input.open(stdin, QIODevice::ReadOnly))
        return;
    const auto z = QJsonDocument::fromJson(input.readLine()).object();
    m_kind = z[u"kind"_s].toString(u"openButton"_s);
    m_more = z[u"more"_s].toBool() && !saveOption();
    m_name = QFileInfo(z[u"name"_s].toString()).fileName();
    m_owner = z[u"owner"_s].toString();
    for (const auto &j : z[u"names"_s].toArray())
        m_names << QFileInfo(j.toString()).fileName();
    m_headline = z[u"headline"_s].toString();
    if (m_headline.isEmpty())
        m_headline = saveOption() ? tr("Save as") : folders() ? tr("Choose a folder") : m_more ? tr("Choose files") : tr("Choose a file");
    m_pushButton = z[u"button"_s].toString();
    if (m_pushButton.isEmpty())
        m_pushButton = saveOption() || m_kind == u"saveMultiple" ? tr("Save") : folders() ? tr("Choose") : tr("Open");
    for (const auto &f : z[u"filters"_s].toArray()) {
        FilterMode n;
        n.label = f[u"label"_s].toString();
        for (const auto &v : f[u"patterns"_s].toArray()) {
            const QString pattern = v.toString();
            n.patterns << QRegularExpression(QRegularExpression::wildcardToRegularExpression(pattern), QRegularExpression::CaseInsensitiveOption);
            if (static const QRegularExpression plain(u"^\\*(\\.[A-Za-z0-9.]+)$"_s); n.suffix.isEmpty())
            {
                // GTK programs write *.[pP][nN][gG] for case-insensitive matching
                static const QRegularExpression pairs(u"\\[(\\w)\\w\\]"_s);
                n.suffix = plain.match(QString(pattern).replace(pairs, u"\\1"_s)).captured(1).toLower();
            }
        }
        for (const auto &m : f[u"mime"_s].toArray()) {
            n.mime << m.toString();
            if (n.suffix.isEmpty())
                if (const auto p = m_db.mimeTypeForName(m.toString()).preferredSuffix(); !p.isEmpty())
                    n.suffix = u'.' + p;
        }
        m_filters << n;
    }
    m_filterMode = qBound(0, z[u"filterMode"_s].toInt(), qMax(0, int(m_filters.size()) - 1));
    m_folder->startPicking([this](const QString &name, const QString &mime) { return matches(name, mime); });
}

QStringList Selection::filters() const
{
    QStringList v;
    for (const auto &f : m_filters)
        v << f.label;
    return v;
}

void Selection::setFilter(int i)
{
    if (i == m_filterMode || i < 0 || i >= m_filters.size())
        return;
    m_filterMode = i;
    Q_EMIT filterChanged();
    m_folder->restore();
}

bool Selection::matches(const QString &name, const QString &mime) const
{
    if (folders())
        return false;
    if (m_filters.isEmpty())
        return true;
    const auto &f = m_filters[m_filterMode];
    for (const auto &v : f.patterns)
        if (v.match(name).hasMatch())
            return true;
    if (f.mime.isEmpty())
        return f.patterns.isEmpty();
    const auto t = mime.isEmpty() ? m_db.mimeTypeForFile(name, QMimeDatabase::MatchExtension) : m_db.mimeTypeForName(mime);
    for (const auto &m : f.mime)
        if (m == u"*/*" || (m.endsWith(u"/*") ? t.name().startsWith(QStringView(m).chopped(1)) : t.inherits(m)))
            return true;
    return false;
}

QString Selection::confirm(const QString &text)
{
    if (m_folder->inTrash() || m_folder->inArchive())
        return tr("Choose a folder outside the trash.");
    const auto chosen = m_folder->chosenAddresses();
    const QString here = m_folder->pathText();
    if (saveOption()) {
        QString name = text.trimmed();
        if (name.isEmpty() || name.contains(u'/') || name == u"." || name == u"..")
            return tr("Type a name without a slash.");
        if (name.toUtf8().size() > 250)
            return tr("The name is too long.");
        const QDir folder(here);
        if (QFileInfo(folder.filePath(name)).isDir()) {
            m_folder->goToText(folder.filePath(name));
            return {};
        }
        if (!m_filters.isEmpty() && QFileInfo(name).suffix().isEmpty())
            name += m_filters[m_filterMode].suffix;
        if (!m_folder->write())
            return tr("You can't save here. Choose another folder.");
        m_destination = QUrl::fromLocalFile(folder.filePath(name));
        if (QFileInfo::exists(m_destination.toLocalFile()))
            Q_EMIT overwritePrompt(name);
        else
            respond({m_destination});
        return {};
    }
    if (folders()) {
        const auto v = chosen.isEmpty() ? QList{QUrl::fromLocalFile(here)} : chosen;
        if (m_kind != u"saveMultiple") {
            respond(m_more ? v : v.first(1));
            return {};
        }
        // Several files at once: nothing is overwritten, same names get a number
        const QDir destination(v.first().toLocalFile());
        if (!QFileInfo(destination.path()).isWritable())
            return tr("You can't save here. Choose another folder.");
        QList<QUrl> targets;
        for (const auto &j : m_names) {
            const QFileInfo f(j);
            QString name = j;
            for (int i = 2; QFileInfo::exists(destination.filePath(name)) || targets.contains(QUrl::fromLocalFile(destination.filePath(name))); ++i)
                name = f.completeBaseName() + u" (%1)"_s.arg(i) + (f.suffix().isEmpty() ? QString() : u'.' + f.suffix());
            targets << QUrl::fromLocalFile(destination.filePath(name));
        }
        respond(targets);
        return {};
    }
    QList<QUrl> files;
    for (const auto &a : chosen)
        if (!QFileInfo(a.toLocalFile()).isDir())
            files << a;
    if (files.isEmpty()) {
        if (chosen.size() == 1)
            m_folder->goToText(chosen.first().toLocalFile());
        return {};
    }
    respond(m_more ? files : files.first(1));
    return {};
}

void Selection::confirmOverwrite()
{
    if (!m_destination.isEmpty())
        respond({m_destination});
}

void Selection::respond(const QList<QUrl> &addresses)
{
    QJsonArray a;
    for (const auto &u : addresses)
        a << QString::fromLatin1(u.toEncoded());
    const auto b = QJsonDocument(QJsonObject{{u"addresses"_s, a}, {u"filterMode"_s, m_filterMode}}).toJson(QJsonDocument::Compact) + '\n';
    fwrite(b.constData(), 1, size_t(b.size()), stdout);
    fflush(stdout);
    QCoreApplication::exit(0);
}
