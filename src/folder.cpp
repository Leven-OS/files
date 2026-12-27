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
#include <QDirIterator>
#include <QSaveFile>
#include <poppler-qt6.h>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QDrag>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QImageReader>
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
// Changes only the orientation mark, adds it when the photo has none
bool turnJpeg(QByteArray &b, bool toRight)
{
    static constexpr uchar right[] = {0, 6, 7, 8, 5, 2, 3, 4, 1}, left[] = {0, 8, 5, 6, 7, 4, 1, 2, 3};
    const auto next = [&](int o) { return (toRight ? right : left)[o >= 1 && o <= 8 ? o : 1]; };
    const auto at = [&](qsizetype i) { return i >= 0 && i < b.size() ? uchar(b[i]) : 0; };
    if (at(0) != 0xff || at(1) != 0xd8)
        return false;
    for (qsizetype i = 2; at(i) == 0xff && at(i + 1) != 0xda && i + 4 < b.size(); i += 2 + (at(i + 2) << 8 | at(i + 3))) {
        if (at(i + 1) != 0xe1 || b.mid(i + 4, 6) != QByteArray("Exif\0\0", 6))
            continue;
        const qsizetype t = i + 10;
        const bool small = b.mid(t, 2) == "II";
        const auto two = [&](qsizetype k) { return small ? at(k) | at(k + 1) << 8 : at(k) << 8 | at(k + 1); };
        const auto four = [&](qsizetype k) { return small ? qint64(two(k)) | qint64(two(k + 2)) << 16 : qint64(two(k)) << 16 | qint64(two(k + 2)); };
        const auto list = t + four(t + 4);
        for (int k = 0; k < two(list); ++k)
            if (const auto e = list + 2 + 12 * k; two(e) == 0x112 && e + 10 < b.size()) {
                b[e + (small ? 8 : 9)] = char(next(two(e + 8)));
                return true;
            }
        // Other data without the mark: a second block would not be read
        return false;
    }
    QByteArray mark = QByteArray::fromHex("ffe100224578696600004d4d002a00000008000101120003000000010000000000000000");
    mark[29] = char(next(1));
    b.insert(2, mark);
    return true;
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
    setupTicker(m_recentDelay, 60, true, [this] { readRecent(); });
    setupTicker(m_contentsDelay, 90, true, [this] { readContents(); });
    connect(this, &Folder::selectionChanged, this, [this] {
        const auto c = singlePath();
        if (!m_contents.isEmpty() && m_contents.value(u"path"_s).toByteArray() != c) {
            m_contents.clear();
            Q_EMIT contentsChanged();
        }
        // Our own save must not move the cursor in the text
        if (m_contents.contains(u"text"_s) && QFileInfo(QFile::decodeName(c)).lastModified().toMSecsSinceEpoch() == m_contents.value(u"time"_s).toLongLong())
            return;
        m_contentsDelay.start();
    });
    connect(this, &Folder::pathChanged, this, &Folder::tabsChanged);
    connect(m_work, &Work::packProgress, this, [this](const QByteArray &goal, qreal ratio) {
        if (!m_packing.contains(goal) || m_packing[goal] == ratio)
            return;
        m_packing[goal] = ratio;
        if (const int i = owner(goal) == m_path ? find(nameFrom(goal)) : -1; i >= 0)
            Q_EMIT dataChanged(index(i), index(i), {Progress, Extent});
    });
    connect(m_work, &Work::packEnd, this, [this](const QByteArray &goal, bool success) {
        m_packing.remove(goal);
        if (success)
            m_ready << goal;
        restore();
    });
    connect(m_spots, &Spots::open_up, this, [this](const QByteArray &c) { go(c); });
    // An open folder would block ejecting the drive
    connect(m_spots, &Spots::ejecting, this, [this](const QByteArray &c) { 
        const auto on = [&](const QByteArray &p) { return p == c || p.startsWith(c + '/'); };
        for (int i = 0; i < m_tabs.size(); ++i)
            if (i != m_tab && on(tabPath(i)))
                m_tabs[i] = {{StopPoint{home(), {}}}, 0};
        if (on(m_path)) go(home()); else Q_EMIT tabsChanged();
    });
    connect(m_work, &Work::done, this, [this](core::Work p, const QList<QByteArray> &created_items, bool back) {
        m_spots->refresh();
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
        if (isHome())
            // The finished row plays first, then the file joins the recent ones
            m_recentDelay.start(p == core::Work::Packing ? 1500 : 60);
        QList<QByteArray> here;
        for (const auto &c : created_items)
            if (p != core::Work::Packing && owner(c) == m_path)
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


QHash<int, QByteArray> Folder::roleNames() const
{
    return {{Label, "label"}, {Icon, "icon"}, {IsFolder, "isFolder"}, {Changed, "changedText"}, {Extent, "sizeText"}, {ChosenCount, "chosenCount"}, {MutedLook, "mutedLook"}, {LinkItem, "link"}, {Preview, "preview"}, {HistoryPos, "kde"}, {Progress, "progress"}};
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
    case Extent: return p.busy ? QString::number(int(m_packing.value(entryPath(index.row())) * 100)) + u"\u00a0%"_s : !p.folder ? sizeText(p.extent) : p.count >= 0 ? tr("%n item(s)", nullptr, int(p.count)) : QString();
    case ChosenCount: return m_chosen.contains(p.name);
    case Progress: return p.busy ? m_packing.value(entryPath(index.row())) : -1.0;
    case MutedLook: return p.busy || p.concealed || p.is_broken || m_cutEntries.contains(entryPath(index.row()));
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


void Folder::keepPlace()
{
    if (!m_switching && m_order >= 0 && m_order < m_history.size() && m_cursor >= 0 && m_searchedText.isEmpty())
        m_history[m_order].chosen = m_entries.value(m_cursor).name;
}
QByteArray Folder::tabPath(int i) const
{
    if (i == m_tab && !m_switching)
        return m_path;
    const auto &k = i == m_tab ? m_history : m_tabs[i].history;
    return k.value(i == m_tab ? m_order : m_tabs[i].order).path;
}
QVariantList Folder::tabs() const
{
    QVariantList v;
    const auto spots = m_spots->spots();
    for (int i = 0; i < m_tabs.size(); ++i) {
        const auto c = tabPath(i);
        const auto d = composeSegments(c);
        QString character = u"folder"_s;
        for (const auto &m : spots)
            if (m.toMap().value(u"path"_s).toByteArray() == c)
                character = m.toMap().value(u"character"_s).toString();
        v << QVariantMap{{u"label"_s, d.isEmpty() ? QString() : d.last().toMap().value(u"label"_s)}, {u"character"_s, character}, {u"path"_s, QFile::decodeName(c)}};
    }
    return v;
}
void Folder::show(int i)
{
    m_tab = i;
    m_history = m_tabs[i].history;
    m_order = m_tabs[i].order;
    const auto p = m_history.value(m_order);
    m_selectAfter = p.chosen.isEmpty() ? QList<QByteArray>() : QList{p.chosen};
    m_renameAfter = false;
    m_switching = true;
    m_waiting.start();
    load(p.path, m_order);
    Q_EMIT tabsChanged();
}
void Folder::setTab(int i)
{
    if (i < 0 || i >= m_tabs.size() || i == m_tab)
        return;
    keepPlace();
    m_tabs[m_tab] = {m_history, m_order};
    show(i);
}
void Folder::openTab(const QByteArray &path)
{
    keepPlace();
    m_tabs[m_tab] = {m_history, m_order};
    m_tabs.insert(m_tab + 1, {{StopPoint{path, {}}}, 0});
    show(m_tab + 1);
}
void Folder::newTab(int line) { if (line < 0 || isFolder(line)) openTab(line < 0 ? home() : entryPath(line)); }
void Folder::newTabAt(int spot)
{
    if (const auto c = m_spots->spots().value(spot).toMap().value(u"path"_s).toByteArray(); !c.isEmpty())
        openTab(c);
}
bool Folder::closeTab(int i)
{
    if (m_tabs.size() < 2 || i < 0 || i >= m_tabs.size())
        return false;
    if (i == m_tab)
        m_tabs[i] = {m_history, m_order};
    m_closed << m_tabs.takeAt(i);
    if (i == m_tab)
        show(qMin(i, int(m_tabs.size()) - 1));
    else {
        m_tab -= i < m_tab;
        Q_EMIT tabsChanged();
    }
    return true;
}
void Folder::reopenTab()
{
    if (m_closed.isEmpty())
        return;
    keepPlace();
    m_tabs[m_tab] = {m_history, m_order};
    m_tabs << m_closed.takeLast();
    show(int(m_tabs.size()) - 1);
}
void Folder::moveTab(int od, int to)
{
    if (od == to || od < 0 || to < 0 || od >= m_tabs.size() || to >= m_tabs.size())
        return;
    m_tabs.move(od, to);
    m_tab = m_tab == od ? to : m_tab - (od < m_tab && to >= m_tab) + (od > m_tab && to <= m_tab);
    Q_EMIT tabsChanged();
}
void Folder::dropOnTab(const QList<QUrl> &addresses, int i, int possible) { if (i >= 0 && i < m_tabs.size()) dropInto(addresses, tabPath(i), possible); }

void Folder::go(const QByteArray &path, const QByteArray &toSelect, int order)
{
    keepPlace();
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
    m_threads.start([=, this, contents = m_archiveContents, dismissed = m_dismissed, descending = m_descending, freshOne = m_switching || path != m_path, switching = m_switching] {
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
            const bool elsewhere = switching || path != m_path || order != m_order;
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
                m_peeked = -1;
                m_switching = false;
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
    addPacking(newer);
    align(std::move(newer));
    if (isHome() && !m_recentDelay.isActive())
        m_recentDelay.start(60);
    Q_EMIT changed();
    for (const auto &goal : std::exchange(m_ready, {}))
        if (const int i = owner(goal) == m_path ? find(nameFrom(goal)) : -1; i >= 0)
            Q_EMIT packed(i);
    if (!m_selectAfter.isEmpty()) {
        const auto names = std::exchange(m_selectAfter, {});
        selectNames(names);
        if (std::exchange(m_renameAfter, false) && m_cursor >= 0)
            Q_EMIT renameRequested(m_cursor);
    }
    supplementDetails();
}

// Archives being written stand where they will end up
void Folder::addPacking(QList<Entry> &list)
{
    if (inArchive() || inTrash() || !m_searchedText.isEmpty())
        return;
    for (auto g = m_packing.cbegin(); g != m_packing.cend(); ++g) {
        const auto name = nameFrom(g.key());
        if (owner(g.key()) != m_path || std::any_of(list.cbegin(), list.cend(), [&](const Entry &p) { return p.name == name; }))
            continue;
        Entry n{name, {}, QString::fromUtf8(name), u"application/zip"_s, {}, false, false, false, false, 0, QDateTime::currentSecsSinceEpoch()};
        n.busy = true;
        const auto mine = n.label.toUtf8();
        qsizetype i = 0;
        while (i < list.size() && (list[i].folder || (m_basedOn == 1 ? !m_descending : [&] {
            const auto other = list[i].label.toUtf8();
            return m_basedOn == 0 && m_descending ? core::precedes(ruststr(mine), ruststr(other)) : core::precedes(ruststr(other), ruststr(mine)); }())))
            ++i;
        list.insert(i, n);
    }
}
void Folder::cancelPack(int line) { if (busy(line)) m_work->cancelPack(entryPath(line)); }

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
    // Deeper folders light up the nearest place, Home is too general
    qsizetype best = 1;
    int found = -1;
    for (int i = 0; i < spots.size(); ++i)
        if (const auto c = spots[i].toMap().value(u"path"_s).toByteArray(); c != home() && c.size() > best && m_path.startsWith(c + '/')) {
            best = c.size();
            found = i;
        }
    return found;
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
    if (line < 0 || line >= count() || busy(line))
        return;
    m_peeked = -1;
    if (span) {
        const int od = m_anchor >= 0 ? m_anchor : qMax(0, m_cursor);
        m_anchor = od;
        if (!addButton)
            m_chosen.clear();
        for (int i = qMin(od, line); i <= qMax(od, line); ++i)
            if (!busy(i))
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
    m_peeked = -1;
    for (const auto &p : std::as_const(m_entries))
        if (!p.busy)
            m_chosen << p.name;
    selectionEdited();
}
void Folder::cancelSelection()
{
    m_anchor = -1;
    if (m_chosen.isEmpty() && m_peeked < 0)
        return;
    m_peeked = -1;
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
        if (i >= 0 && i < count() && !busy(i))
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
    // An archive being written is stepped over
    if (busy(destination))
        destination = qBound(0, destination + (destination < m_cursor ? -1 : 1), count() - 1);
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
    if (m_chosen.isEmpty() && m_peeked >= 0 && m_peeked < m_recent.size())
        return {m_recent[m_peeked].name};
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
    if (i < 0 || i >= count() || busy(i))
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
    if (m_chosen.isEmpty() && m_peeked >= 0)
        return openRecent(m_peeked);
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
    const auto *p = !m_chosen.isEmpty() && find(*m_chosen.cbegin()) >= 0 ? &m_entries[find(*m_chosen.cbegin())] : single();
    if (!p)
        return v;
    const auto services = KApplicationTrader::queryByMimeType(p->folder ? u"inode/directory"_s : p->mime);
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
    if (!chosenPaths().isEmpty() && !inTrash())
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
    if (inTrash() || inArchive() || chosenPaths().isEmpty())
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
    name.truncate(240);
    QByteArray goal = bytes(core::vacant(slice(join(kde, name + ".zip"))));
    for (int n = 2; m_packing.contains(goal); ++n)
        goal = bytes(core::vacant(slice(join(kde, name + " (" + QByteArray::number(n) + ").zip"))));
    m_packing[goal] = 0;
    cancelSelection();
    if (kde == m_path && m_searchedText.isEmpty()) {
        auto list = m_entries;
        addPacking(list);
        align(std::move(list));
        Q_EMIT changed();
        if (const int i = find(nameFrom(goal)); i >= 0)
            Q_EMIT reveal(i);
    }
    m_work->pack(goal, [co, goal](const core::Core &j) { return j.pack(toCore(co), slice(goal)); });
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
void Folder::moveTo(int spot)
{
    if (const auto c = m_spots->spots().value(spot).toMap().value(u"path"_s).toByteArray(); c == TrashPath)
        toTrash();
    else if (!c.isEmpty() && !inTrash() && !inArchive())
        transfer(chosenPaths(), c, true);
}
void Folder::dropOnSegment(const QList<QUrl> &addresses, int band, int possible) { dropInto(addresses, m_segments.value(band).toMap().value(u"path"_s).toByteArray(), possible); }
void Folder::dropOnLocation(const QList<QUrl> &addresses, int spot, int possible) { dropInto(addresses, m_spots->spots().value(spot).toMap().value(u"path"_s).toByteArray(), possible); }


bool Folder::isHome() const { return m_path == home(); }
const Folder::Entry *Folder::single() const
{
    if (m_chosen.size() == 1)
        if (const int i = find(*m_chosen.cbegin()); i >= 0)
            return &m_entries[i];
    return m_chosen.isEmpty() && m_peeked >= 0 && m_peeked < m_recent.size() ? &m_recent[m_peeked] : nullptr;
}
QByteArray Folder::singlePath() const { const auto *p = single(); return p ? join(m_path, p->name) : QByteArray(); }

QVariantMap Folder::detail() const
{
    const auto *p = single();
    if (!p) {
        if (m_chosen.isEmpty())
            return {{u"count"_s, 0}};
        quint64 b = 0;
        bool folder = false;
        QStringList icons;
        for (const auto &e : m_entries)
            if (m_chosen.contains(e.name)) {
                b += e.extent;
                folder |= e.folder;
                if (icons.size() < 3)
                    icons << (e.folder ? (e.icon.isEmpty() ? u"folder"_s : e.icon) : mimeIcon(e.mime));
            }
        return {{u"count"_s, howManyChosen()}, {u"icons"_s, icons}, {u"sizeText"_s, folder ? QString() : sizeText(b)}};
    }
    const auto c = singlePath();
    const auto plain = !inTrash() && !inArchive();
    const auto mime = QMimeDatabase().mimeTypeForName(p->folder ? u"inode/directory"_s : p->mime);
    // The shared database does not translate the most common one
    const auto kind = p->mime == u"text/plain"_s && !p->folder ? tr("Text") : mime.comment();
    return {{u"count"_s, 1}, {u"label"_s, p->label}, {u"folder"_s, p->folder}, {u"icon"_s, p->folder ? (p->icon.isEmpty() ? u"folder"_s : p->icon) : mimeIcon(p->mime)},
        {u"kind"_s, kind.left(1).toUpper() + kind.mid(1)}, {u"mime"_s, p->folder ? QString() : p->mime}, {u"address"_s, address(c)},
        {u"sizeText"_s, !p->folder ? sizeText(p->extent) : p->count >= 0 ? tr("%n item(s)", nullptr, int(p->count)) : QString()},
        {u"changedText"_s, dayDate(p->changed)}, {u"archive"_s, plain && !p->folder && core::is_archive(slice(p->name))},
        {u"preview"_s, p->folder || !plain ? QString() : Previews::previewAddress(c, p->mime, p->changed, p->extent, 512)},
        {u"where"_s, inTrash() ? QFile::decodeName(nameFrom(owner(p->original))) : owner(c) == m_path ? QString() : QFile::decodeName(nameFrom(owner(c)))}};
}

// Slow parts of the pane: pages, text, names in an archive
void Folder::readContents()
{
    const auto *p = single();
    if (!p || p->folder || inTrash() || inArchive())
        return;
    const auto c = singlePath();
    m_threads.start([this, c, mime = p->mime, extent = p->extent, changed = p->changed] {
        QVariantMap v;
        const auto name = QFile::decodeName(c);
        if (core::is_archive(slice(c))) {
            const auto a = core::archive(slice(c));
            const auto o = a->listing(slice(QByteArray()), false, core::BasedOn::Label, false);
            QVariantList names;
            for (const auto &e : o.entries)
                if (names.size() < 6)
                    names << QVariantMap{{u"label"_s, text(e.view_display)}, {u"folder"_s, e.folder}};
            v = {{u"names"_s, names}, {u"more"_s, int(o.entries.size()) - int(names.size())}};
        } else if (mime == u"application/pdf"_s) {
            if (const auto d = Poppler::Document::load(name); d && !d->isLocked())
                v = {{u"pages"_s, d->numPages()}, {u"page"_s, u"image://preview/%1/%2/512/"_s.arg(QString::fromLatin1(c.toHex())).arg(changed)}};
        } else if (extent <= 65536 && QMimeDatabase().mimeTypeForName(mime).inherits(u"text/plain"_s)) {
            QFile f(name);
            if (f.open(QFile::ReadOnly)) {
                const auto b = f.readAll();
                QStringDecoder utf(QStringDecoder::Utf8);
                const QString t = utf(b);
                if (!utf.hasError() && !b.contains('\0'))
                    v = {{u"text"_s, t}, {u"write"_s, QFileInfo(name).isWritable() && !b.contains('\r')}, {u"time"_s, QFileInfo(name).lastModified().toMSecsSinceEpoch()}};
            }
        }
        else if (mime == u"image/jpeg"_s || mime == u"image/png"_s) {
            // Others need a converted copy, that is what Photos does
            QImageReader r(name);
            const auto s = r.size();
            if (s.isValid() && r.transformation() == QImageIOHandler::TransformationNone && qint64(s.width()) * s.height() <= 40'000'000)
                v = {{u"wallpaper"_s, true}};
            v[u"turns"_s] = QFileInfo(name).isWritable();
        }
        if (!v.isEmpty())
            QMetaObject::invokeMethod(this, [this, c, v] { if (c == singlePath()) { m_contents = v; m_contents.insert(u"path"_s, c); Q_EMIT contentsChanged(); } }, Qt::QueuedConnection);
    });
}
void Folder::rotate(bool toRight)
{
    const auto *p = single();
    if (!p || inTrash() || inArchive())
        return;
    m_threads.start([this, c = singlePath(), mime = p->mime, toRight] {
        const auto name = QFile::decodeName(c);
        bool success = false;
        if (QFile f(name); mime == u"image/jpeg"_s && f.open(QFile::ReadOnly)) {
            auto b = f.readAll();
            f.close();
            success = turnJpeg(b, toRight);
            QSaveFile v(name);
            success = success && v.open(QFile::WriteOnly) && v.write(b) == b.size() && v.commit();
        } else if (mime == u"image/png"_s) {
            const auto o = QImage(name).transformed(QTransform().rotate(toRight ? 90 : -90));
            QSaveFile v(name);
            success = !o.isNull() && v.open(QFile::WriteOnly) && o.save(&v, "png") && v.commit();
        }
        if (!success)
            QMetaObject::invokeMethod(this, [this, name] { m_work->reportError(tr("“%1” can't be rotated.").arg(QFileInfo(name).fileName())); }, Qt::QueuedConnection);
        else
            QMetaObject::invokeMethod(this, [this] { restore(); m_recentDelay.start(); }, Qt::QueuedConnection);
    });
}
bool Folder::saveText(const QString &t)
{
    const auto name = QFile::decodeName(m_contents.value(u"path"_s).toByteArray());
    if (name.isEmpty() || !m_contents.value(u"write"_s).toBool() || QFileInfo(name).lastModified().toMSecsSinceEpoch() != m_contents.value(u"time"_s).toLongLong())
        return false;
    QSaveFile f(name);
    if (!f.open(QFile::WriteOnly) || f.write(t.toUtf8()) < 0 || !f.commit())
        return false;
    m_contents[u"time"_s] = QFileInfo(name).lastModified().toMSecsSinceEpoch();
    return true;
}

void Folder::readRecent()
{
    if (!isHome() || m_matches)
        return;
    m_threads.start([this] {
        QList<Entry> v;
        QStringList folders;
        for (const auto l : {QStandardPaths::DesktopLocation, QStandardPaths::DocumentsLocation, QStandardPaths::DownloadLocation, QStandardPaths::PicturesLocation, QStandardPaths::MusicLocation, QStandardPaths::MoviesLocation})
            if (const auto d = QStandardPaths::writableLocation(l); d != QDir::homePath() && !folders.contains(d))
                folders << d;
        const auto add = [&](const QFileInfo &i) {
            const auto time = i.lastModified().toSecsSinceEpoch();
            if (v.size() >= 8 && time <= v.last().changed)
                return;
            Entry e{QFile::encodeName(i.filePath()), {}, i.fileName(), QMimeDatabase().mimeTypeForFile(i, QMimeDatabase::MatchExtension).name(), {}, false, i.isSymLink(), false, false, quint64(i.size()), time};
            v.insert(std::upper_bound(v.begin(), v.end(), e, [](const Entry &a, const Entry &b) { return a.changed > b.changed; }), e);
            v.resize(qMin<qsizetype>(v.size(), 8));
        };
        for (const auto &i : QDir(QDir::homePath()).entryInfoList(QDir::Files))
            add(i);
        // A huge library must not keep the disk busy
        int budget = 20000;
        for (const auto &d : folders)
            for (QDirIterator i(d, QDir::Files, QDirIterator::Subdirectories); i.hasNext() && budget-- > 0;)
                add(i.nextFileInfo());
        QMetaObject::invokeMethod(this, [this, v] {
            const auto same = [](const Entry &a, const Entry &b) { return a.name == b.name && a.changed == b.changed; };
            if (std::equal(v.begin(), v.end(), m_recent.begin(), m_recent.end(), same))
                return;
            const auto before = m_recent.value(m_peeked).name;
            m_recent = v;
            if (m_peeked >= 0) {
                m_peeked = -1;
                for (int i = 0; i < v.size(); ++i)
                    if (v[i].name == before)
                        m_peeked = i;
                Q_EMIT selectionChanged();
            }
            Q_EMIT recentChanged();
        }, Qt::QueuedConnection);
    });
}
QVariantList Folder::recent() const
{
    QVariantList v;
    for (const auto &e : m_recent)
        v << QVariantMap{{u"path"_s, QString::fromLatin1(e.name.toHex())}, {u"label"_s, e.label}, {u"icon"_s, mimeIcon(e.mime)}, {u"changedText"_s, dayDate(e.changed)}, {u"preview"_s, Previews::previewAddress(e.name, e.mime, e.changed, e.extent)}};
    return v;
}
void Folder::peek(int i)
{
    m_chosen.clear();
    m_anchor = m_cursor = -1;
    m_peeked = i >= 0 && i < m_recent.size() ? i : -1;
    Q_EMIT cursorChanged();
    selectionEdited();
}
void Folder::openRecent(int i) { if (i >= 0 && i < m_recent.size()) openFile(m_recent[i].name, m_recent[i].mime); }
void Folder::showRecent(int i) { if (i >= 0 && i < m_recent.size()) go(owner(m_recent[i].name), nameFrom(m_recent[i].name)); }
