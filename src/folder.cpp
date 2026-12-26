// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "folder.h"
#include "spots.h"
#include "previews.h"
#include "work.h"
#include <KApplicationTrader>
#include <KIO/ApplicationLauncherJob>
#include "opening.h"
#include <KService>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QDrag>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QMimeData>
#include <QMimeDatabase>
#include <QProcess>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTemporaryDir>

using namespace Qt::StringLiterals;

namespace {
constexpr auto TypeGnome = "x-special/gnome-copied-files";
constexpr auto TypeKde = "application/x-kde-cutselection";
constexpr int MaxFolders = 1000;
QByteArray home() { return QFile::encodeName(QDir::cleanPath(QDir::homePath())); }
core::BasedOn coreSortBy(int p) { return p == 1 ? core::BasedOn::Changed : p == 2 ? core::BasedOn::Extent : p == 3 ? core::BasedOn::Kind : core::BasedOn::Label; }
QString folderKey(const QByteArray &c) { return u"folders/"_s + QString::fromLatin1(QCryptographicHash::hash(c, QCryptographicHash::Sha1).toHex().left(16)); }

QByteArray archiveFrom(QByteArray c)
{
    for (; c.size() > 1 && c.startsWith('/'); c = owner(c))
        if (core::is_archive(slice(nameFrom(c))) && QFileInfo(QFile::decodeName(c)).isFile())
            return c;
    return {};
}
QByteArray insideArchive(const QByteArray &archive, const QByteArray &path) { return path.mid(archive.size() + 1); }
// Files opened straight from an archive are view copies, cleaned after a day
QString peekFolder() { return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/" PROJECT_ID "/z-archive"_s; }

QMimeData *toClipboard(const QList<QByteArray> &paths, bool cutOut)
{
    auto *m = new QMimeData;
    QByteArray list, gnome = cutOut ? "cut" : "copy";
    QStringList text;
    for (const auto &c : paths) {
        const auto a = address(c).toEncoded();
        list += a + "\r\n";
        gnome += '\n' + a;
        text << QFile::decodeName(c);
    }
    m->setData(u"text/uri-list"_s, list);
    m->setData(QLatin1String(TypeGnome), gnome);
    m->setData(QLatin1String(TypeKde), cutOut ? "1" : "0");
    m->setText(text.join(u'\n'));
    return m;
}
QString dayDate(qint64 s)
{
    if (s <= 0)
        return {};
    const auto t = QDateTime::fromSecsSinceEpoch(s);
    const auto daysLeft = t.date().daysTo(QDate::currentDate());
    const QString time = QLocale().toString(t.time(), u"H:mm"_s);
    return daysLeft == 0 ? Folder::tr("today %1").arg(time) : daysLeft == 1 ? Folder::tr("yesterday %1").arg(time) : QLocale().toString(t.date(), QLocale().language() == QLocale::Czech ? u"d. M. yyyy"_s : QLocale().dateFormat(QLocale::ShortFormat));
}
}

Folder::Folder(Work *work, Spots *spots, QObject *parent)
    : QAbstractListModel(parent), m_work(work), m_spots(spots),
      m_settings(QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + u"/" PROJECT_ID "/files.ini"_s, QSettings::IniFormat)
{
    m_dismissed = m_settings.value(u"dismissed"_s, false).toBool();
    m_basedOn = m_settings.value(u"based_on"_s, 0).toInt();
    m_descending = m_settings.value(u"descending"_s, false).toBool();
    m_tileSize = qBound(48, m_settings.value(u"tile"_s, 96).toInt(), 192);
    m_threads.setMaxThreadCount(3);
    m_threads.start([] {
        const auto prior = QDir(peekFolder()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        for (const auto &d : prior)
            if (d.lastModified().daysTo(QDateTime::currentDateTime()) > 1)
                QDir(d.filePath()).removeRecursively();
    });
    const auto setupTicker = [this](QTimer &t, int ms, bool once, auto co) {
        t.setInterval(ms);
        t.setSingleShot(once);
        connect(&t, &QTimer::timeout, this, co);
    };
    // Changes are batched so extraction does not redraw the folder a thousand times
    setupTicker(m_restoring, 120, true, [this] { restore(); });
    setupTicker(m_waiting, 300, true, [this] { m_loading = true; Q_EMIT changed(); });
    setupTicker(m_searchTick, 120, false, [this] { readSearch(); });
    setupTicker(m_searchDelay, 150, true, [this] {
        if (inArchive())
            return searchInArchive();
        m_searching.emplace(core::search(slice(m_path), ruststr(m_searchedText.toUtf8()), m_dismissed));
        m_searchTick.start();
    });
    connect(m_spots, &Spots::open_up, this, [this](const QByteArray &c) { go(c); });
    // An open folder would block ejecting the drive
    connect(m_spots, &Spots::ejecting, this, [this](const QByteArray &c) { if (m_path == c || m_path.startsWith(c + '/')) go(QFile::encodeName(QDir::homePath())); });
    connect(m_work, &Work::done, this, [this](core::Work p, const QList<QByteArray> &created_items, bool back) {
        if (p == core::Work::Opening) {
            for (const auto &c : created_items) {
                // Edits would not return to the archive, so the program saves them elsewhere
                const auto j = QFile::decodeName(c);
                QFile::setPermissions(j, QFile::ReadOwner);
                openFile(c, QMimeDatabase().mimeTypeForFile(j).name());
            }
            return;
        }
        // Extracted from the open archive: show where it is
        if (p == core::Work::Extracting && !back && inArchive() && !created_items.isEmpty() && owner(created_items[0]) == owner(m_archive))
            return go(owner(m_archive), nameFrom(created_items[0]));
        QList<QByteArray> here;
        for (const auto &c : created_items)
            if (owner(c) == m_path)
                here << nameFrom(c);
        if (!here.isEmpty())
            m_selectAfter = here;
        m_renameAfter = p == core::Work::NewFolder && !back && !here.isEmpty();
        restore();
    });
    connect(m_spots, &Spots::changed, this, [this] { m_segments = composeSegments(m_path); Q_EMIT pathChanged(); });
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, &Folder::evaluateClipboard);
}
Folder::~Folder()
{
    ++m_number;
}

void Folder::begin(const QStringList &arguments)
{
    const auto path = [](const QString &a) {
        QByteArray c = a.isEmpty() ? home() : a.startsWith(u"trash:"_s) ? TrashPath : QUrl(a).isLocalFile() ? pathFrom(QUrl::fromEncoded(a.toUtf8())) : QFile::encodeName(QDir::cleanPath(QDir::current().absoluteFilePath(a)));
        if (c.size() > 1 && c.endsWith('/') && c != TrashPath)
            c.chop(1);
        return c;
    };
    const auto c = path(arguments.value(0));
    // Several items mean "show them in the folder", even if the first is a folder or archive
    if (c == TrashPath || (arguments.size() < 2 && (!archiveFrom(c).isEmpty() || !QFileInfo(QFile::decodeName(c)).isFile()))) {
        go(c);
        return;
    }
    go(owner(c), nameFrom(c));
    for (const auto &a : arguments.mid(1))
        if (const auto following = path(a); owner(following) == owner(c))
            m_selectAfter << nameFrom(following);
}


QVariantList Folder::pictures() const
{
    if (inTrash() || inArchive() || !m_searchedText.isEmpty())
        return {};
    QList<int> best;
    for (int i = 0; i < count(); ++i) {
        const auto &p = m_entries[i];
        if (p.folder || !p.mime.startsWith(u"image/"_s) || (best.size() == 3 && p.changed <= m_entries[best[2]].changed) || Previews::previewAddress({}, p.mime, 0, p.extent).isEmpty())
            continue;
        best.insert(std::upper_bound(best.begin(), best.end(), i, [this](int a, int b) { return m_entries[a].changed > m_entries[b].changed; }), i);
        best.resize(qMin<qsizetype>(best.size(), 3));
    }
    if (best.size() < 3)
        return {};
    QVariantList v;
    for (int i : best)
        v << QVariantMap{{u"line"_s, i}, {u"label"_s, m_entries[i].label}, {u"preview"_s, Previews::previewAddress(entryPath(i), m_entries[i].mime, m_entries[i].changed, m_entries[i].extent, 512)}};
    return v;
}

QHash<int, QByteArray> Folder::roleNames() const
{
    return {{Label, "label"}, {Icon, "icon"}, {IsFolder, "isFolder"}, {Changed, "changedText"}, {Extent, "sizeText"}, {ChosenCount, "chosenCount"}, {MutedLook, "mutedLook"}, {LinkItem, "link"}, {Preview, "preview"}, {HistoryPos, "kde"}};
}

QString Folder::mimeIcon(const QString &mime)
{
    static QHash<QString, QString> alsoKnown;
    auto &i = alsoKnown[mime];
    if (i.isEmpty()) {
        const auto t = QMimeDatabase().mimeTypeForName(mime);
        i = QIcon::hasThemeIcon(t.iconName()) ? t.iconName() : QIcon::hasThemeIcon(t.genericIconName()) ? t.genericIconName() : u"text-x-generic"_s;
    }
    return i;
}

QVariant Folder::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= count())
        return {};
    const auto &p = m_entries[index.row()];
    switch (role) {
    case Label: return p.label;
    case Icon: return p.folder ? (p.icon.isEmpty() ? u"folder"_s : p.icon) : mimeIcon(p.mime);
    case IsFolder: return p.folder;
    case Changed: return dayDate(p.changed);
    case Extent: return !p.folder ? sizeText(p.extent) : p.count >= 0 ? tr("%n item(s)", nullptr, int(p.count)) : QString();
    case ChosenCount: return m_chosen.contains(p.name);
    case MutedLook: return p.concealed || p.is_broken || m_cutEntries.contains(entryPath(index.row()));
    case LinkItem: return p.link;
    case Preview: return p.folder || inArchive() ? QString() : Previews::previewAddress(entryPath(index.row()), p.mime, p.changed, p.extent);
    case HistoryPos: {
        if (inTrash())
            return p.original.isEmpty() ? tr("unknown") : QFile::decodeName(p.original.startsWith(home() + '/') ? "~" + owner(p.original).mid(home().size()) : owner(p.original));
        const auto i = p.name.lastIndexOf('/');
        return i < 0 ? QString() : QFile::decodeName(p.name.left(i));
    }
    default: return {};
    }
}

Folder::Entry Folder::fromCore(const core::Entry &p)
{
    static const QMimeDatabase db;
    Entry v{bytes(p.name), bytes(p.original), text(p.view_display), {}, {}, p.folder, p.link, p.is_broken, p.concealed, p.extent, p.changed};
    if (!v.folder)
        v.mime = db.mimeTypeForFile(v.label, QMimeDatabase::MatchExtension).name();
    return v;
}


void Folder::go(const QByteArray &path, const QByteArray &toSelect, int order)
{
    if (m_order >= 0 && m_order < m_history.size() && m_cursor >= 0 && m_searchedText.isEmpty())
        m_history[m_order].chosen = m_entries.value(m_cursor).name;
    m_selectAfter = toSelect.isEmpty() ? QList<QByteArray>() : QList{toSelect};
    m_renameAfter = false;
    m_waiting.start();
    load(path, order < 0 ? -2 : order);
}

void Folder::restore()
{
    if (m_path.isEmpty())
        return;
    if (!m_searchedText.isEmpty()) {
        m_searchDelay.start();
        return;
    }
    if (m_reader)
        m_again = true;
    else
        load(m_path, m_order);
}

void Folder::load(const QByteArray &path, int order)
{
    const int number = ++m_number;
    m_reader = true;
    m_again = false;
    const auto based_on = coreSortBy(m_basedOn);
    const auto archive = archiveFrom(path);
    const QFileInfo file(QFile::decodeName(archive));
    const auto changed = archive.isEmpty() ? 0 : file.lastModified().toMSecsSinceEpoch(), extent = archive.isEmpty() ? 0 : file.size();
    if (m_archiveContents && (m_archiveContents->path != archive || m_archiveContents->changed != changed || m_archiveContents->extent != extent)) {
        m_archiveContents->a->cancel();
        m_archiveContents.reset();
    }
    if (!archive.isEmpty() && !m_archiveContents)
        m_archiveContents = std::make_shared<Archive>(Archive{archive, changed, extent, core::archive(slice(archive))});
    m_threads.start([=, this, contents = m_archiveContents, dismissed = m_dismissed, descending = m_descending, freshOne = path != m_path] {
        // Watch starts before reading, so changes in between are not lost
        std::shared_ptr<rust::Box<core::Watcher>> watcher;
        if (freshOne)
            watcher = std::make_shared<rust::Box<core::Watcher>>(core::watch(slice(path == TrashPath ? QFile::encodeName(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)) + "/Trash/info" : contents ? owner(archive) : path)));
        const auto v = path == TrashPath ? core::trash_listing(m_work->core(), based_on, descending) : contents ? contents->a->listing(slice(insideArchive(archive, path)), dismissed, based_on, descending) : core::listing(slice(path), dismissed, based_on, descending);
        List s{{}, v.error, v.write};
        s.entries.reserve(qsizetype(v.entries.size()));
        for (const auto &p : v.entries) {
            s.entries << fromCore(p);
            if (auto &x = s.entries.last(); x.folder && contents)
                x.count = contents->a->count(slice(insideArchive(archive, join(path, x.name))), dismissed);
            else if (x.folder)
                x.icon = Spots::folderIcon(join(path, x.name));
        }
        QMetaObject::invokeMethod(this, [=, this] {
            if (number != m_number)
                return;
            m_reader = false;
            m_waiting.stop();
            m_loading = false;
            const bool elsewhere = path != m_path || order != m_order;
            // The folder vanished: show the nearest existing one
            if (!elsewhere && s.error == core::Kind::Missing && path != "/")
                return go(owner(path), {}, m_order);
            if (elsewhere) {
                if (order == -2) {
                    m_history = m_history.mid(0, m_order + 1);
                    m_history << StopPoint{path, {}};
                    m_order = int(m_history.size()) - 1;
                } else {
                    m_order = order;
                    m_history[m_order].path = path;
                }
                m_searching.reset();
                m_searchTick.stop();
                m_searchDelay.stop();
                m_searchedText.clear();
                beginResetModel();
                m_entries.clear();
                m_chosen.clear();
                m_editedRow.clear();
                m_path = path;
                m_archive = archive;
                endResetModel();
                m_segments = composeSegments(path);
                m_cursor = m_anchor = -1;
                m_grid = m_settings.value(folderKey(path), false).toBool();
                if (watcher)
                    watchFolder(std::move(*watcher));
                Q_EMIT searchChanged();
                Q_EMIT displayChanged();
                Q_EMIT pathChanged();
            }
            receive(s);
            // Something was read, but the archive is incomplete
            if (elsewhere && contents && s.error != core::Kind::NoneX && !s.entries.isEmpty())
                m_work->reportError(m_error);
            if (m_again)
                restore();
        }, Qt::QueuedConnection);
    });
}

void Folder::watchFolder(rust::Box<core::Watcher> &&watcher)
{
    m_onWatcher.reset();
    m_watcher.emplace(std::move(watcher));
    if ((*m_watcher)->descriptor() < 0)
        return;
    m_onWatcher = std::make_unique<QSocketNotifier>((*m_watcher)->descriptor(), QSocketNotifier::Read);
    connect(m_onWatcher.get(), &QSocketNotifier::activated, this, [this] {
        if ((*m_watcher)->changed() && !m_restoring.isActive())
            m_restoring.start();
    });
}

void Folder::receive(const List &s)
{
    m_write = s.write && !inTrash();
    m_isDone = true;
    m_error = s.error == core::Kind::NoneX ? QString() : Work::sentence(s.error);
    auto newer = s.entries;
    if (m_matches)
        newer.removeIf([this](const Entry &p) { return !p.folder && !m_matches(p.label, p.mime); });
    align(std::move(newer));
    Q_EMIT changed();
    if (!m_selectAfter.isEmpty()) {
        const auto names = std::exchange(m_selectAfter, {});
        selectNames(names);
        if (std::exchange(m_renameAfter, false) && m_cursor >= 0)
            Q_EMIT renameRequested(m_cursor);
    }
    supplementDetails();
}

// Change only what differs so the list does not jump and selection stays
void Folder::align(QList<Entry> &&newer)
{
    const QByteArray cursor = m_entries.value(m_cursor).name;
    QHash<QByteArray, qsizetype> kde;
    kde.reserve(newer.size());
    for (qsizetype i = 0; i < newer.size(); ++i)
        kde.insert(newer[i].name, i);
    for (const auto &p : std::as_const(m_entries))
        if (const auto i = kde.constFind(p.name); i != kde.cend() && newer[*i].folder == p.folder) {
            auto &n = newer[*i];
            if (n.count == -2)
                n.count = p.count;
            if (n.changed == p.changed && n.extent == p.extent)
                n.mime = p.mime;
        }
    for (int i = count() - 1; i >= 0; --i) {
        if (kde.contains(m_entries[i].name))
            continue;
        int od = i;
        while (od > 0 && !kde.contains(m_entries[od - 1].name))
            --od;
        beginRemoveRows({}, od, i);
        m_entries.remove(od, i - od + 1);
        endRemoveRows();
        i = od;
    }
    bool order = true;
    for (qsizetype i = 1; i < m_entries.size() && order; ++i)
        order = kde[m_entries[i - 1].name] < kde[m_entries[i].name];
    if (!order || m_entries.isEmpty()) {
        beginResetModel();
        m_entries = std::move(newer);
        endResetModel();
    } else {
        for (qsizetype i = 0; i < newer.size();) {
            if (i < m_entries.size() && m_entries[i].name == newer[i].name) {
                m_entries[i] = newer[i];
                ++i;
                continue;
            }
            auto k = i;
            while (k < newer.size() && (i >= m_entries.size() || newer[k].name != m_entries[i].name))
                ++k;
            beginInsertRows({}, int(i), int(k) - 1);
            for (auto j = i; j < k; ++j)
                m_entries.insert(j, newer[j]);
            endInsertRows();
            i = k;
        }
        if (!m_entries.isEmpty())
            Q_EMIT dataChanged(index(0), index(count() - 1));
    }
    m_chosen.removeIf([&](const QByteArray &j) { return !kde.contains(j); });
    const auto i = kde.constFind(cursor);
    m_anchor = -1;
    m_cursor = i != kde.cend() && !cursor.isEmpty() ? int(*i) : qMin(m_cursor, count() - 1);
    Q_EMIT cursorChanged();
    Q_EMIT selectionChanged();
}

void Folder::supplementDetails()
{
    if (inArchive())
        return;
    struct Todo { QByteArray name; bool folder; };
    QList<Todo> todos;
    for (const auto &p : std::as_const(m_entries))
        if (p.folder || (p.extent > 0 && !p.is_broken && p.mime == u"application/octet-stream"_s))
            todos << Todo{p.name, p.folder};
    if (todos.isEmpty())
        return;
    m_threads.start([=, this, number = int(m_number), path = m_path, dismissed = m_dismissed] {
        QHash<QByteArray, std::pair<qint64, QString>> v;
        const QMimeDatabase db;
        for (const auto &u : todos) {
            if (number != m_number)
                return;
            const auto c = join(path, u.name);
            v[u.name] = u.folder ? std::pair{qint64(core::count(slice(c), dismissed)), QString()} : std::pair{qint64(-1), db.mimeTypeForFile(QFile::decodeName(c)).name()};
        }
        QMetaObject::invokeMethod(this, [=, this] {
            if (number != m_number || m_entries.isEmpty())
                return;
            for (auto &p : m_entries)
                if (const auto i = v.constFind(p.name); i != v.cend()) {
                    p.count = i->first;
                    if (!p.folder)
                        p.mime = i->second;
                }
            Q_EMIT dataChanged(index(0), index(count() - 1), {Extent, Icon, Preview});
        }, Qt::QueuedConnection);
    });
}


void Folder::search(const QString &t)
{
    if (t == m_searchedText || inTrash())
        return;
    const bool beginning = m_searchedText.isEmpty();
    m_searchedText = t;
    m_searching.reset();
    m_searchTick.stop();
    m_searchDelay.stop();
    if (beginning)
        cancelSelection();
    if (t.trimmed().isEmpty()) {
        m_searchedText.clear();
        m_loading = false;
        restore();
    } else {
        m_loading = true;
        m_searchDelay.start();
    }
    Q_EMIT searchChanged();
    Q_EMIT changed();
}

void Folder::searchInArchive()
{
    if (!m_archiveContents || m_archiveContents->path != m_archive)
        return;
    ++m_number;
    m_reader = false;
    List s{{}, core::Kind::NoneX, false};
    for (const auto &p : m_archiveContents->a->find(slice(insideArchive(m_archive, m_path)), ruststr(m_searchedText.toUtf8()), m_dismissed, coreSortBy(m_basedOn), m_descending))
        s.entries << fromCore(p);
    m_loading = false;
    receive(s);
}

void Folder::readSearch()
{
    if (!m_searching)
        return;
    const bool end = (*m_searching)->done();
    ++m_number;
    m_reader = false;
    List s{{}, core::Kind::NoneX, false};
    for (const auto &p : (*m_searching)->results(coreSortBy(m_basedOn), m_descending))
        s.entries << fromCore(p);
    m_loading = !end;
    if (end)
        m_searchTick.stop();
    // Keep the previous content until results arrive, to avoid flicker
    if (end || !s.entries.isEmpty()) {
        receive(s);
        m_write = false;
    }
    Q_EMIT changed();
}


QString Folder::label() const { return m_segments.isEmpty() ? QString() : m_segments.last().toMap().value(u"label"_s).toString(); }
QString Folder::pathText() const { return QFile::decodeName(m_path); }

QVariantList Folder::composeSegments(const QByteArray &path) const
{
    const auto band = [](const QByteArray &c, const QString &n) { return QVariantMap{{u"path"_s, c}, {u"label"_s, n}}; };
    if (path.isEmpty())
        return {};
    if (path == TrashPath)
        return {band(path, tr("Trash"))};
    // Start from the nearest sidebar place: Home, a disk, or the whole system
    QByteArray base = "/";
    QString label = tr("System");
    const auto spots = m_spots->spots();
    for (const auto &m : spots) {
        const auto map = m.toMap();
        const auto c = map.value(u"path"_s).toByteArray();
        const auto character = map.value(u"character"_s).toString();
        if ((character == u"home"_s || character == u"disk"_s || character == u"flashDrive"_s) && c.size() > base.size() && (path == c || path.startsWith(c + '/'))) {
            base = c;
            label = map.value(u"label"_s).toString();
        }
    }
    QVariantList v{band(base, label)};
    QByteArray c = base;
    for (const auto &d : path.mid(base.size()).split('/'))
        if (!d.isEmpty()) {
            c = join(c, d);
            v << band(c, QString::fromUtf8(d));
        }
    return v;
}
int Folder::spot() const
{
    const auto spots = m_spots->spots();
    for (int i = 0; i < spots.size(); ++i)
        if (spots[i].toMap().value(u"path"_s).toByteArray() == m_path)
            return i;
    return -1;
}

QString Folder::goToText(const QString &t)
{
    QString s = t.trimmed();
    if (s.startsWith(u"trash:"_s)) {
        go(TrashPath);
        return {};
    }
    if (s.startsWith(u"file:"_s))
        s = QUrl(s).toLocalFile();
    if (s == u"~"_s || s.startsWith(u"~/"_s))
        s = QDir::homePath() + s.mid(1);
    if (s.isEmpty())
        return Work::sentence(core::Kind::Missing);
    // Unchanged text keeps the exact path, even if a name is not valid text
    if (s == pathText())
        return {};
    const QFileInfo i(QDir::cleanPath(QDir(pathText()).absoluteFilePath(s)));
    if (const auto c = QFile::encodeName(i.filePath()); !archiveFrom(c).isEmpty()) {
        go(c);
        return {};
    }
    if (!i.exists())
        return tr("Nothing like that is here. Check the path.");
    const auto c = QFile::encodeName(i.filePath());
    if (i.isDir())
        go(c);
    else
        go(owner(c), nameFrom(c));
    return {};
}
void Folder::goToSegment(int i)
{
    const auto c = m_segments.value(i).toMap().value(u"path"_s).toByteArray();
    if (c.isEmpty() || c == m_path)
        return;
    // After going up, the folder we came from stays selected
    const auto remainder = m_path.mid(c == "/" ? 1 : c.size() + 1);
    go(c, remainder.left(remainder.indexOf('/') < 0 ? remainder.size() : remainder.indexOf('/')));
}
void Folder::goToLocation(int i)
{
    if (const auto m = m_spots->spots().value(i).toMap(); m.contains(u"disk"_s) && m[u"path"_s].toByteArray().isEmpty())
        return m_spots->attach(i);
    if (const auto c = m_spots->spots().value(i).toMap().value(u"path"_s).toByteArray(); !c.isEmpty() && (c != m_path || !m_searchedText.isEmpty()))
        go(c);
}
void Folder::back() { if (canUndo()) go(m_history[m_order - 1].path, m_history[m_order - 1].chosen, m_order - 1); }
void Folder::forward() { if (canGoForward()) go(m_history[m_order + 1].path, m_history[m_order + 1].chosen, m_order + 1); }
void Folder::up() { if (canGoUp()) go(owner(m_path), nameFrom(m_path)); }


void Folder::setHidden(bool yes)
{
    m_dismissed = yes;
    m_settings.setValue(u"dismissed"_s, yes);
    Q_EMIT displayChanged();
    restore();
}
void Folder::setGrid(bool yes)
{
    if (m_grid == yes)
        return;
    m_grid = yes;
    m_settings.beginGroup(u"folders"_s);
    if (m_settings.childKeys().size() > MaxFolders)
        m_settings.remove(QString());
    m_settings.endGroup();
    if (yes)
        m_settings.setValue(folderKey(m_path), true);
    else
        m_settings.remove(folderKey(m_path));
    Q_EMIT displayChanged();
}
void Folder::setTileSize(int v)
{
    m_tileSize = qBound(48, v, 192);
    m_settings.setValue(u"tile"_s, m_tileSize);
    Q_EMIT displayChanged();
}
void Folder::sort(int based_on)
{
    m_descending = based_on == m_basedOn ? !m_descending : based_on == 1 || based_on == 2;
    m_basedOn = based_on;
    m_settings.setValue(u"based_on"_s, m_basedOn);
    m_settings.setValue(u"descending"_s, m_descending);
    Q_EMIT displayChanged();
    restore();
}
void Folder::turn() { sort(m_basedOn); }


int Folder::find(const QByteArray &name) const
{
    for (int i = 0; i < count(); ++i)
        if (m_entries[i].name == name)
            return i;
    return -1;
}
void Folder::selectionEdited()
{
    if (!m_entries.isEmpty())
        Q_EMIT dataChanged(index(0), index(count() - 1), {ChosenCount});
    Q_EMIT selectionChanged();
}
void Folder::setCursor(int i)
{
    m_cursor = i;
    Q_EMIT cursorChanged();
}
void Folder::selectNames(const QList<QByteArray> &names)
{
    m_chosen.clear();
    int first = -1;
    const QSet<QByteArray> wanted(names.begin(), names.end());
    for (int i = 0; i < count(); ++i)
        if (wanted.contains(m_entries[i].name)) {
            m_chosen << m_entries[i].name;
            if (first < 0)
                first = i;
        }
    selectionEdited();
    if (first >= 0) {
        m_anchor = first;
        setCursor(first);
        Q_EMIT reveal(first);
    }
}
void Folder::selection(int line, bool addButton, bool span)
{
    if (line < 0 || line >= count())
        return;
    if (span) {
        const int od = m_anchor >= 0 ? m_anchor : qMax(0, m_cursor);
        m_anchor = od;
        if (!addButton)
            m_chosen.clear();
        for (int i = qMin(od, line); i <= qMax(od, line); ++i)
            m_chosen << m_entries[i].name;
    } else {
        m_anchor = line;
        const auto &j = m_entries[line].name;
        if (!addButton)
            m_chosen = {j};
        else if (!m_chosen.remove(j))
            m_chosen << j;
    }
    setCursor(line);
    selectionEdited();
}
void Folder::selectAll()
{
    for (const auto &p : std::as_const(m_entries))
        m_chosen << p.name;
    selectionEdited();
}
void Folder::cancelSelection()
{
    m_anchor = -1;
    if (m_chosen.isEmpty())
        return;
    m_chosen.clear();
    selectionEdited();
}
void Folder::beginRectangle(bool addButton)
{
    if (!addButton)
        cancelSelection();
    m_base = m_chosen;
}
void Folder::rectangle(const QList<int> &lines)
{
    auto v = m_base;
    for (const int i : lines)
        if (i >= 0 && i < count())
            v << m_entries[i].name;
    if (v == m_chosen)
        return;
    m_chosen = v;
    if (!lines.isEmpty())
        setCursor(qBound(0, lines.last(), count() - 1));
    selectionEdited();
}
void Folder::shiftCursor(int destination, bool span, bool cursorOnly)
{
    if (m_entries.isEmpty())
        return;
    destination = qBound(0, destination, count() - 1);
    if (cursorOnly)
        setCursor(destination);
    else
        selection(destination, false, span);
    Q_EMIT reveal(destination);
}
void Folder::jumpToCharacter(const QString &t)
{
    const bool further = m_latestLetter.isValid() && m_latestLetter.elapsed() < 1000;
    m_latestLetter.start();
    m_letters = further ? m_letters + t : t;
    const auto key = [](const QString &s) { return text(core::search_key(ruststr(s.toUtf8()))); };
    const bool allSame = m_letters.count(m_letters[0]) == m_letters.size();
    const auto k = key(allSame ? m_letters.left(1) : m_letters);
    const int od = allSame ? m_cursor + 1 : qMax(0, m_cursor);
    for (int n = 0; n < count(); ++n)
        if (const int i = (od + n) % count(); key(m_entries[i].label).startsWith(k))
            return shiftCursor(i, false, false);
}

QList<QByteArray> Folder::chosenPaths() const
{
    QList<QByteArray> v;
    for (int i = 0; i < count(); ++i)
        if (m_chosen.contains(m_entries[i].name))
            v << entryPath(i);
    return v;
}

QString Folder::summary() const
{
    QString t = m_searchedText.isEmpty() ? tr("%n item(s)", nullptr, count()) : tr("%n found", nullptr, count());
    if (m_chosen.isEmpty())
        return t;
    quint64 b = 0;
    bool file = false;
    for (const auto &p : m_entries)
        if (!p.folder && m_chosen.contains(p.name)) {
            b += p.extent;
            file = true;
        }
    t += u", "_s + tr("%n selected", nullptr, howManyChosen());
    return file ? t + u" ("_s + sizeText(b) + u')' : t;
}


void Folder::open_up(int i)
{
    if (i < 0 || i >= count())
        return;
    if (inTrash())
        return m_work->reportError(tr("Restore the item first, then it can be opened."));
    if (m_entries[i].folder)
        go(entryPath(i));
    else if (m_matches)
        Q_EMIT picked();
    else if (inArchive())
        openFromArchive(i);
    else
        openFile(entryPath(i), m_entries[i].mime);
}
void Folder::openSelection()
{
    if (howManyChosen() == 1 || inTrash())
        return open_up(m_chosen.isEmpty() ? -1 : find(*m_chosen.cbegin()));
    if (m_matches)
        return Q_EMIT picked();
    // With several folders selected only files open, to avoid a flood of windows
    int n = 0;
    for (int i = 0; i < count() && n < 20; ++i)
        if (!m_entries[i].folder && m_chosen.contains(m_entries[i].name)) {
            open_up(i);
            ++n;
        }
}
void Folder::openFromArchive(int i)
{
    if (core::is_archive(slice(m_entries[i].name)))
        return m_work->reportError(tr("“%1” is an archive inside an archive. Extract it first, then open it.").arg(m_entries[i].label));
    if (m_entries[i].link)
        return m_work->reportError(tr("“%1” is only a link to another file. Extract the whole archive.").arg(m_entries[i].label));
    QDir().mkpath(peekFolder());
    QTemporaryDir d(peekFolder() + u"/XXXXXX"_s);
    if (!d.isValid())
        return m_work->reportError(Work::sentence(core::Kind::Spot));
    d.setAutoRemove(false);
    takeOut(m_archive, {insideArchive(m_archive, entryPath(i))}, QFile::encodeName(d.path()), true);
}
void Folder::takeOut(const QByteArray &archive, const QList<QByteArray> &inside, const QByteArray &destination, bool forOpening)
{
    if (!inside.isEmpty())
        m_work->withArchive(archive, [=](const core::Core &j, const std::string &h) { return j.extract_selection(slice(archive), toCore(inside), slice(destination), h, forOpening); });
}
void Folder::openFile(const QByteArray &path, const QString &mime)
{
    // An archive opens here as a folder unless another program was chosen
    if (core::is_archive(slice(path)))
        if (const auto s = KApplicationTrader::preferredService(mime); !s || s->desktopEntryName() == QGuiApplication::desktopFileName())
            return go(path);
    // A downloaded script must not run on double click
    auto *u = opening(address(path), mime, this);
    connect(u, &KJob::result, this, [this, path](KJob *j) {
        if (j->error() && j->error() != KJob::KilledJobError)
            m_work->reportError(tr("“%1” couldn't be opened. No program for this kind of file may be installed.").arg(QString::fromUtf8(nameFrom(path))));
    });
    u->start();
}
QVariantList Folder::programs() const
{
    QVariantList v;
    const int i = m_chosen.isEmpty() ? -1 : find(*m_chosen.cbegin());
    if (i < 0)
        return v;
    const auto services = KApplicationTrader::queryByMimeType(m_entries[i].folder ? u"inode/directory"_s : m_entries[i].mime);
    for (const auto &s : services)
        if (v.size() < 10)
            v << QVariantMap{{u"label"_s, s->name()}, {u"id"_s, s->storageId()}};
    return v;
}
void Folder::openWith(const QString &id)
{
    const auto s = KService::serviceByStorageId(id);
    if (!s)
        return;
    auto *u = new KIO::ApplicationLauncherJob(s, this);
    QList<QUrl> addresses;
    for (const auto &c : chosenPaths())
        addresses << address(c);
    u->setUrls(addresses);
    connect(u, &KJob::result, this, [this, s](KJob *j) { if (j->error()) m_work->reportError(tr("%1 couldn't be started.").arg(s->name())); });
    u->start();
}
void Folder::launchWindow(const QByteArray &path) const { QProcess::startDetached(QCoreApplication::applicationFilePath(), {QString::fromLatin1(address(path).toEncoded())}); }
void Folder::openInNewWindow(int i) { if (isFolder(i)) launchWindow(entryPath(i)); }


void Folder::copy(bool cutOut)
{
    if (!m_chosen.isEmpty() && !inTrash())
        QGuiApplication::clipboard()->setMimeData(selectionToClipboard(cutOut));
}
QMimeData *Folder::selectionToClipboard(bool cutOut) const
{
    const auto paths = chosenPaths();
    if (!inArchive())
        return toClipboard(paths, cutOut);
    // Extracted only where pasted or dropped; only our Files understands this
    auto *m = new QMimeData;
    QList<QUrl> addresses;
    for (const auto &c : paths)
        addresses << addressInArchive(c);
    m->setUrls(addresses);
    return m;
}
QList<QUrl> Folder::chosenAddresses() const
{
    QList<QUrl> v;
    for (const auto &c : chosenPaths())
        v << address(c);
    return v;
}
void Folder::copyPath()
{
    QStringList v;
    for (const auto &c : chosenPaths())
        v << QFile::decodeName(c);
    QGuiApplication::clipboard()->setText(v.isEmpty() ? pathText() : v.join(u'\n'));
}
void Folder::evaluateClipboard()
{
    QSet<QByteArray> v;
    if (const auto *m = QGuiApplication::clipboard()->mimeData(); m && (m->data(QLatin1String(TypeGnome)).startsWith("cut") || m->data(QLatin1String(TypeKde)) == "1"))
        for (const auto &u : m->urls())
            v << pathFrom(u);
    if (v == m_cutEntries)
        return;
    m_cutEntries = v;
    if (!m_entries.isEmpty())
        Q_EMIT dataChanged(index(0), index(count() - 1), {MutedLook});
}
bool Folder::canInsert() const
{
    const auto *m = QGuiApplication::clipboard()->mimeData();
    return m_write && m && m->hasUrls();
}
void Folder::insert()
{
    if (inTrash() || !m_searchedText.isEmpty())
        return;
    const auto *m = QGuiApplication::clipboard()->mimeData();
    if (!m || !m->hasUrls())
        return;
    const bool relocate = m->data(QLatin1String(TypeGnome)).startsWith("cut") || m->data(QLatin1String(TypeKde)) == "1";
    take_over(m->urls(), m_path, relocate);
    if (relocate)
        QGuiApplication::clipboard()->clear();
}
void Folder::take_over(const QList<QUrl> &addresses, const QByteArray &destination, bool relocate)
{
    if (!archiveFrom(destination).isEmpty())
        return m_work->reportError(tr("Nothing can be added to an open archive. Extract it, add the files and compress it again."));
    QList<QByteArray> co;
    QMap<QByteArray, QList<QByteArray>> fromArchive;
    for (const auto &u : addresses) {
        if (const auto c = pathFrom(u); !c.isEmpty() && c != destination)
            co << c;
        else if (const auto v = pathInArchive(u); !v.isEmpty())
            if (const auto a = archiveFrom(v); !a.isEmpty() && a != v)
                fromArchive[a] << insideArchive(a, v);
    }
    transfer(co, destination, relocate);
    for (const auto &[a, inside] : fromArchive.asKeyValueRange())
        takeOut(a, inside, destination, false);
}
void Folder::transfer(const QList<QByteArray> &co, const QByteArray &destination, bool relocate)
{
    if (!co.isEmpty())
        m_work->launch([=](const core::Core &j) { return relocate ? j.relocate(toCore(co), slice(destination)) : j.copy(toCore(co), slice(destination)); }, true);
}


void Folder::toTrash()
{
    if (inTrash() || inArchive() || m_chosen.isEmpty())
        return;
    m_work->launch([c = chosenPaths()](const core::Core &j) { return j.to_trash(toCore(c)); }, false);
}
QString Folder::prepareErase()
{
    m_toErase = inArchive() ? QList<QByteArray>() : chosenPaths();
    return m_toErase.size() == 1 ? m_entries[find(*m_chosen.cbegin())].label : QString();
}
void Folder::erase()
{
    if (const auto co = std::exchange(m_toErase, {}); !co.isEmpty())
        m_work->launch([=](const core::Core &j) { return j.erase(toCore(co)); }, true);
}
void Folder::emptyTrash() { m_work->launch([](const core::Core &j) { return j.empty_out(); }, true); }
void Folder::restoreFromTrash()
{
    if (inTrash() && !m_chosen.isEmpty())
        m_work->launch([c = chosenPaths()](const core::Core &j) { return j.restore(toCore(c)); }, false);
}
void Folder::newFolder()
{
    if (m_write && m_searchedText.isEmpty())
        m_work->launch([c = m_path, n = tr("New folder").toUtf8()](const core::Core &j) { return j.new_folder(slice(c), slice(n)); }, false);
}
bool Folder::onlyArchives() const
{
    return !inTrash() && !inArchive() && !m_chosen.isEmpty() && std::all_of(m_chosen.cbegin(), m_chosen.cend(), [this](const QByteArray &j) { const int i = find(j); return i >= 0 && !m_entries[i].folder && core::is_archive(slice(j)); });
}
void Folder::expand()
{
    if (onlyArchives())
        m_work->launch([c = chosenPaths()](const core::Core &j) { return j.expand(toCore(c), {}); }, true);
}
void Folder::extractAll()
{
    if (inArchive())
        m_work->withArchive(m_archive, [c = QList{m_archive}](const core::Core &j, const std::string &h) { return j.expand(toCore(c), h); });
}
void Folder::extractChosen()
{
    if (!inArchive())
        return;
    QList<QByteArray> co;
    for (const auto &c : chosenPaths())
        co << insideArchive(m_archive, c);
    takeOut(m_archive, co, owner(m_archive), false);
}
void Folder::pack()
{
    const auto co = chosenPaths();
    if (inTrash() || inArchive() || co.isEmpty())
        return;
    // One item names the archive; several use the folder name
    const auto kde = owner(co[0]);
    QByteArray name = nameFrom(co.size() == 1 ? co[0] : kde);
    if (const auto i = name.lastIndexOf('.'); co.size() == 1 && i > 0 && !m_entries[find(*m_chosen.cbegin())].folder)
        name.truncate(i);
    if (name.isEmpty())
        name = tr("Archive").toUtf8();
    m_work->launch([co, goal = join(kde, name.left(240) + ".zip")](const core::Core &j) { return j.pack(toCore(co), slice(goal)); }, true);
}
QString Folder::titleProblem(const QString &name) const
{
    const int i = editedRow();
    if (i < 0 || name == m_entries[i].label)
        return {};
    const auto b = name.toUtf8();
    if (b.isEmpty() || b.contains('/') || b == "." || b == "..")
        return Work::sentence(core::Kind::BadTitle);
    if (b.size() > 255)
        return Work::sentence(core::Kind::LongTitle);
    const QFileInfo f(QFile::decodeName(join(owner(entryPath(i)), b)));
    return f.exists() || f.isSymLink() ? Work::sentence(core::Kind::Exists) : QString();
}
void Folder::beginEditing(int i)
{
    if (inArchive())
        return;
    m_editedRow = m_entries.value(i).name;
    Q_EMIT cursorChanged();
}
void Folder::endEditing(const QString &name)
{
    const int i = editedRow();
    m_editedRow.clear();
    if (i >= 0 && !name.isEmpty() && name != m_entries[i].label)
        m_work->launch([c = entryPath(i), n = name.toUtf8()](const core::Core &j) { return j.rename(slice(c), slice(n)); }, false);
    Q_EMIT cursorChanged();
}


void Folder::drag(QQuickItem *origin)
{
    if (m_chosen.isEmpty() || !origin || !origin->window())
        return;
    // Data is built at once, the selection may change before dragging starts
    auto *data_ = selectionToClipboard(false);
    const bool copyOnly = inArchive();
    const int i = qMax(0, m_cursor);
    const auto icon = data(index(i), Icon).toString();
    auto *window = origin->window();
    // After the mouse handler ends: dragging has its own event loop
    QMetaObject::invokeMethod(this, [=] {
        origin->ungrabMouse();
        auto *d = new QDrag(window);
        d->setMimeData(data_);
        d->setPixmap(QIcon::fromTheme(icon).pixmap(QSize(48, 48), window->devicePixelRatio()));
        d->setHotSpot({24, 24});
        d->exec(copyOnly ? Qt::DropActions(Qt::CopyAction) : Qt::CopyAction | Qt::MoveAction | Qt::LinkAction, Qt::CopyAction);
    }, Qt::QueuedConnection);
}
bool Folder::canDrop(int line) const
{
    if (line >= 0)
        return !inTrash() && !inArchive() && isFolder(line) && !chosenCount(line);
    return m_write || inTrash();
}
void Folder::dropInto(const QList<QUrl> &addresses, const QByteArray &destination, int possible)
{
    QList<QByteArray> co;
    for (const auto &u : addresses)
        if (const auto c = pathFrom(u); !c.isEmpty() && c != destination)
            co << c;
    if (addresses.isEmpty() || destination.isEmpty())
        return;
    if (destination == TrashPath && inTrash())
        return;
    if (destination == TrashPath && co.isEmpty())
        return;
    if (destination == TrashPath)
        return m_work->launch([=](const core::Core &j) { return j.to_trash(toCore(co)); }, false);
    // Same disk moves, another copies; Ctrl always copies, Shift always moves
    const auto k = QGuiApplication::queryKeyboardModifiers();
    const bool smi = possible & Qt::MoveAction;
    const bool relocate = smi && !co.isEmpty() && !(k & Qt::ControlModifier) && ((k & Qt::ShiftModifier) || core::same_disk(slice(co.first()), slice(destination)));
    take_over(addresses, destination, relocate);
}
void Folder::release(const QList<QUrl> &addresses, int line, int possible)
{
    if (canDrop(line))
        dropInto(addresses, line >= 0 ? entryPath(line) : m_path, possible);
}
void Folder::dropOnSegment(const QList<QUrl> &addresses, int band, int possible) { dropInto(addresses, m_segments.value(band).toMap().value(u"path"_s).toByteArray(), possible); }
void Folder::dropOnLocation(const QList<QUrl> &addresses, int spot, int possible) { dropInto(addresses, m_spots->spots().value(spot).toMap().value(u"path"_s).toByteArray(), possible); }
