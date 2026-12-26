// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "conversions.h"
#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QSet>
#include <QSettings>
#include <QSize>
#include <QSocketNotifier>
#include <QThreadPool>
#include <QTimer>
#include <QVariantList>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class Spots;
class Work;
class QMimeData;
class QQuickItem;

// Open folder, trash or search results; items and path always change together
class Folder : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QString label READ label NOTIFY pathChanged)
    Q_PROPERTY(QString pathText READ pathText NOTIFY pathChanged)
    Q_PROPERTY(QVariantList segments READ segments NOTIFY pathChanged)
    Q_PROPERTY(int spot READ spot NOTIFY pathChanged)
    Q_PROPERTY(bool inTrash READ inTrash NOTIFY pathChanged)
    // Inside an archive: read only, items are extracted
    Q_PROPERTY(bool inArchive READ inArchive NOTIFY pathChanged)
    Q_PROPERTY(bool write READ write NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY pathChanged)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY pathChanged)
    Q_PROPERTY(bool canGoUp READ canGoUp NOTIFY pathChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool isDone READ isDone NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)
    // Three newest images for the strip: line, label, preview; fewer than three = empty
    Q_PROPERTY(QVariantList pictures READ pictures NOTIFY changed)
    Q_PROPERTY(int howManyChosen READ howManyChosen NOTIFY selectionChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY selectionChanged)
    // The renamed item is tracked by name as its row may move; -1 = none
    Q_PROPERTY(int editedRow READ editedRow NOTIFY cursorChanged)
    Q_PROPERTY(int cursor READ cursor NOTIFY cursorChanged)
    Q_PROPERTY(QString searched_text READ searched_text WRITE search NOTIFY searchChanged)
    Q_PROPERTY(bool dismissed READ dismissed WRITE setHidden NOTIFY displayChanged)
    Q_PROPERTY(bool grid READ grid WRITE setGrid NOTIFY displayChanged)
    Q_PROPERTY(int based_on READ based_on NOTIFY displayChanged)
    Q_PROPERTY(bool descending READ descending NOTIFY displayChanged)
    Q_PROPERTY(int tileSize READ tileSize WRITE setTileSize NOTIFY displayChanged)
public:
    enum Role { Label = Qt::UserRole + 1, Icon, IsFolder, Changed, Extent, ChosenCount, MutedLook, LinkItem, Preview, HistoryPos };
    Folder(Work *work, Spots *spots, QObject *parent = nullptr);
    ~Folder() override;
    void begin(const QStringList &arguments);
    // Open or Save window for another program: matching files only, then chosen
    void startPicking(std::function<bool(const QString &, const QString &)> matches) { m_matches = std::move(matches); }

    QVariantList pictures() const;
    int rowCount(const QModelIndex &r = {}) const override { return r.isValid() ? 0 : int(m_entries.size()); }
    QVariant data(const QModelIndex &i, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString label() const;
    QString pathText() const;
    QVariantList segments() const { return m_segments; }
    int spot() const;
    bool inTrash() const { return m_path == TrashPath; }
    bool inArchive() const { return !m_archive.isEmpty(); }
    bool write() const { return m_write; }
    bool canUndo() const { return m_order > 0; }
    bool canGoForward() const { return m_order + 1 < m_history.size(); }
    bool canGoUp() const { return !inTrash() && m_path != "/"; }
    bool loading() const { return m_loading; }
    bool isDone() const { return m_isDone; }
    QString error() const { return m_error; }
    int count() const { return int(m_entries.size()); }
    int howManyChosen() const { return int(m_chosen.size()); }
    QString summary() const;
    int editedRow() const { return m_editedRow.isEmpty() ? -1 : find(m_editedRow); }
    int cursor() const { return m_cursor; }
    QString searched_text() const { return m_searchedText; }
    bool dismissed() const { return m_dismissed; }
    bool grid() const { return m_grid; }
    int based_on() const { return m_basedOn; }
    bool descending() const { return m_descending; }
    int tileSize() const { return m_tileSize; }
    void search(const QString &text);
    void setHidden(bool yes);
    void setGrid(bool yes);
    void setTileSize(int v);

    Q_INVOKABLE void sort(int based_on);
    Q_INVOKABLE void turn();
    Q_INVOKABLE void open_up(int line);
    Q_INVOKABLE void openSelection();
    Q_INVOKABLE void openInNewWindow(int line);
    Q_INVOKABLE void newWindow() { launchWindow(m_path); }
    Q_INVOKABLE QVariantList programs() const;
    Q_INVOKABLE void openWith(const QString &id);
    // Returns why not; empty = going there
    Q_INVOKABLE QString goToText(const QString &text);
    Q_INVOKABLE void goToSegment(int i);
    Q_INVOKABLE void goToLocation(int i);
    Q_INVOKABLE void back();
    Q_INVOKABLE void forward();
    Q_INVOKABLE void up();
    Q_INVOKABLE void restore();

    Q_INVOKABLE bool chosenCount(int line) const { return line >= 0 && line < count() && m_chosen.contains(m_entries[line].name); }
    Q_INVOKABLE bool isFolder(int line) const { return line >= 0 && line < count() && m_entries[line].folder; }
    Q_INVOKABLE QString name(int line) const { return line >= 0 && line < count() ? m_entries[line].label : QString(); }
    Q_INVOKABLE void selection(int line, bool addButton, bool span);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void cancelSelection();
    // Rubber band: selection is recomputed from the original one
    Q_INVOKABLE void beginRectangle(bool addButton);
    Q_INVOKABLE void rectangle(const QList<int> &lines);
    Q_INVOKABLE void shiftCursor(int destination, bool span, bool cursorOnly);
    Q_INVOKABLE void jumpToCharacter(const QString &text);

    Q_INVOKABLE void copy(bool cutOut);
    Q_INVOKABLE void copyPath();
    Q_INVOKABLE bool canInsert() const;
    Q_INVOKABLE void insert();
    Q_INVOKABLE void toTrash();
    Q_INVOKABLE QString prepareErase();
    Q_INVOKABLE int toErase() const { return int(m_toErase.size()); }
    Q_INVOKABLE void erase();
    Q_INVOKABLE void emptyTrash();
    Q_INVOKABLE void restoreFromTrash();
    Q_INVOKABLE void newFolder();
    Q_INVOKABLE bool onlyArchives() const;
    Q_INVOKABLE void expand();
    Q_INVOKABLE void extractAll();
    Q_INVOKABLE void extractChosen();
    Q_INVOKABLE void pack();
    // Why renaming would fail, empty = fine
    Q_INVOKABLE QString titleProblem(const QString &name) const;
    Q_INVOKABLE void beginEditing(int line);
    Q_INVOKABLE void endEditing(const QString &name);

    Q_INVOKABLE void drag(QQuickItem *origin);
    // Drop target: line = folder row, -1 = this folder; returns whether possible
    Q_INVOKABLE bool canDrop(int line) const;
    Q_INVOKABLE void release(const QList<QUrl> &addresses, int line, int possible);
    Q_INVOKABLE void dropOnSegment(const QList<QUrl> &addresses, int band, int possible);
    Q_INVOKABLE void dropOnLocation(const QList<QUrl> &addresses, int spot, int possible);
Q_SIGNALS:
    void pathChanged();
    void changed();
    void selectionChanged();
    void cursorChanged();
    void searchChanged();
    void displayChanged();
    void reveal(int line);
    void renameRequested(int line);
    void picked();
private:
    struct Entry {
        QByteArray name, original;
        QString label, mime, icon;
        bool folder, link, is_broken, concealed;
        quint64 extent;
        qint64 changed;
        // -2 = not yet known, -1 = cannot tell
        qint64 count = -2;
    };
    struct StopPoint { QByteArray path, chosen; };
    struct List { QList<Entry> entries; core::Kind error; bool write; };
    // Read archive, valid until the file changes
    struct Archive { QByteArray path; qint64 changed, extent; rust::Box<core::Archive> a; };

    void go(const QByteArray &path, const QByteArray &toSelect = {}, int order = -1);
    void load(const QByteArray &path, int order);
    void receive(const List &s);
    void align(QList<Entry> &&newer);
    void supplementDetails();
    void watchFolder(rust::Box<core::Watcher> &&watcher);
    void readSearch();
    void setCursor(int i);
    void selectNames(const QList<QByteArray> &names);
    void selectionEdited();
    void launchWindow(const QByteArray &path) const;
    void searchInArchive();
    void openFromArchive(int i);
    void takeOut(const QByteArray &archive, const QList<QByteArray> &inside, const QByteArray &destination, bool forOpening);
    void take_over(const QList<QUrl> &addresses, const QByteArray &destination, bool relocate);
    QMimeData *selectionToClipboard(bool cutOut) const;
    void openFile(const QByteArray &path, const QString &mime);
    void evaluateClipboard();
    void transfer(const QList<QByteArray> &co, const QByteArray &destination, bool relocate);
    void dropInto(const QList<QUrl> &addresses, const QByteArray &destination, int possible);
    QVariantList composeSegments(const QByteArray &path) const;
    QByteArray entryPath(int i) const { return join(m_path, m_entries[i].name); }
    QList<QByteArray> chosenPaths() const;
public:
    Q_INVOKABLE QList<QUrl> chosenAddresses() const;
private:
    int find(const QByteArray &name) const;
    static Entry fromCore(const core::Entry &p);
    static QString mimeIcon(const QString &mime);

    std::function<bool(const QString &name, const QString &mime)> m_matches;
    Work *m_work;
    Spots *m_spots;
    QSettings m_settings;
    QByteArray m_path;
    // Path of the archive we are inside; empty = ordinary folder
    QByteArray m_archive;
    std::shared_ptr<Archive> m_archiveContents;
    QVariantList m_segments;
    QList<Entry> m_entries;
    QSet<QByteArray> m_chosen, m_base, m_cutEntries;
    QList<QByteArray> m_selectAfter, m_toErase;
    QByteArray m_editedRow;
    bool m_renameAfter = false;
    int m_cursor = -1, m_anchor = -1;
    QList<StopPoint> m_history;
    int m_order = -1;
    std::atomic_int m_number = 0;
    bool m_loading = false, m_isDone = false, m_write = false, m_again = false, m_reader = false;
    QString m_error, m_searchedText, m_letters;
    QElapsedTimer m_latestLetter;
    bool m_dismissed, m_grid = false, m_descending;
    int m_basedOn, m_tileSize;
    std::optional<rust::Box<core::Watcher>> m_watcher;
    std::unique_ptr<QSocketNotifier> m_onWatcher;
    std::optional<rust::Box<core::Searching>> m_searching;
    QTimer m_restoring, m_waiting, m_searchTick, m_searchDelay;
    QThreadPool m_threads;
};
