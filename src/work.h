// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "conversions.h"
#include <KJob>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>
#include <deque>
#include <functional>
#include <string>
#include <vector>

class Notice : public KJob
{
    Q_OBJECT
public:
    explicit Notice(std::function<void()> cancel) : m_cancel(std::move(cancel)) { setCapabilities(Killable); }
    void start() override {}
    void reveal(const QString &headline, const QString &text, qreal ratio);
    void end(const QString &error, const QString &done);
protected:
    bool doKill() override { m_cancel(); return true; }
private:
    std::function<void()> m_cancel;
    QString m_headline, m_text;
};
class KUiServerV2JobTracker;

class Work : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool is_running READ is_running NOTIFY changed)
    // Shown only after a while, quick jobs must not flash
    Q_PROPERTY(bool shown READ shown NOTIFY changed)
    Q_PROPERTY(bool packing READ packing NOTIFY changed)
    Q_PROPERTY(QString progress READ progress NOTIFY changed)
    Q_PROPERTY(qreal ratio READ ratio NOTIFY changed)
    Q_PROPERTY(QString messageText READ messageText NOTIFY changed)
    // Last job can be undone, not after permanent delete (Ctrl+Z would undo an older one)
    Q_PROPERTY(bool messageUndoable READ messageUndoable NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QVariantMap conflict READ conflict NOTIFY conflictChanged)
    // Archive waiting for a password: label, is_bad (last one wrong); empty = none
    Q_PROPERTY(QVariantMap locked READ locked NOTIFY lockedChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
public:
    using Beginning = std::function<rust::Box<core::Job>(const core::Core &)>;
    // Packing is followed by the row of the new archive
    void pack(const QByteArray &goal, Beginning z) { Todo u{std::move(z), {}, {}, {}}; u.goal = goal; enqueue(std::move(u), true); }
    void cancelPack(const QByteArray &goal);
    explicit Work(QObject *parent = nullptr);
    const core::Core &core() const { return *m_core; }
    void launch(Beginning z, bool queued) { enqueue({std::move(z), {}, {}, {}}, queued); }
    // Job with one archive: asks password if locked, remembers it until the window closes
    using WithPassword = std::function<rust::Box<core::Job>(const core::Core &, const std::string &secret)>;
    void withArchive(const QByteArray &archive, WithPassword co) { withArchive(archive, std::move(co), m_passwords.value(archive), false); }

    bool is_running() const { return !m_runningJobs.empty() || !m_series.empty(); }
    bool shown() const { return m_shown; }
    bool packing() const { return m_packing; }
    QString progress() const { return m_progress; }
    qreal ratio() const { return m_ratio; }
    QString messageText() const { return m_messageText; }
    bool messageUndoable() const { return m_undoable; }
    QString error() const { return m_error; }
    QVariantMap conflict() const { return m_conflict; }
    QVariantMap locked() const;
    bool canUndo() const { return m_core->can_undo().je; }
    bool canRedo() const { return m_core->can_redo().je; }

    // option: 0 skip, 1 keep both, 2 replace
    Q_INVOKABLE void respond(int option, bool forAll);
    Q_INVOKABLE void cancelConflict();
    Q_INVOKABLE void submitPassword(const QString &secret);
    Q_INVOKABLE void withoutPassword();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void cancelAll();
    Q_INVOKABLE void undo();
    Q_INVOKABLE void again();
    Q_INVOKABLE void forgetMessage() { if (!m_messageText.isEmpty()) { m_messageText.clear(); Q_EMIT changed(); } }
    Q_INVOKABLE void closeError() { reportError({}); }
    void reportError(const QString &text);
    static QString sentence(core::Kind kind);
Q_SIGNALS:
    void changed();
    void conflictChanged();
    void lockedChanged();
    void packProgress(const QByteArray &goal, qreal ratio);
    void packEnd(const QByteArray &goal, bool success);
    void done(core::Work work, const QList<QByteArray> &created_items, bool back);
private:
    struct Todo { Beginning beginning; QByteArray archive; WithPassword withPassword; std::string secret; bool wasEntered = false; QByteArray goal = {}; };
    struct RunningJobs {
        rust::Box<core::Job> u;
        QElapsedTimer time;
        Todo todo;
    };
    void enqueue(Todo u, bool queued);
    void withArchive(const QByteArray &archive, WithPassword co, const std::string &secret, bool wasEntered);
    void step();
    void following();
    void complete(const RunningJobs &b);
    QString activityDescription(const core::TaskStatus &s) const;
    QString progressDescription(const core::TaskStatus &s) const;
    QString doneDescription(core::Work p, quint64 count, bool back) const;
    QElapsedTimer m_lastShown;
    QString m_activity;
    KUiServerV2JobTracker *m_tracker = nullptr;
    QPointer<Notice> m_outerNotice;
    rust::Box<core::Core> m_core;
    std::vector<RunningJobs> m_runningJobs;
    std::deque<Todo> m_series;
    // The running job from the queue (at most one)
    const core::Job *m_fromQueue = nullptr;
    const core::Job *m_asking = nullptr;
    QTimer m_tick, m_dimTimer;
    bool m_packing = false, m_shown = false, m_undoable = false;
    QString m_progress, m_messageText, m_error;
    qreal m_ratio = -1;
    QVariantMap m_conflict;
    struct Locked { QByteArray path; bool is_bad; WithPassword co; };
    std::deque<Locked> m_lockedJobs;
    QHash<QByteArray, std::string> m_passwords;
};
