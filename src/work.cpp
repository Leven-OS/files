// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "work.h"
#include <KUiServerV2JobTracker>

using namespace Qt::StringLiterals;
using core::Kind;
using P = core::Work;

void Notice::reveal(const QString &headline, const QString &text, qreal ratio)
{
    if (std::exchange(m_headline, headline) != headline)
        Q_EMIT description(this, headline);
    if (std::exchange(m_text, text) != text)
        Q_EMIT infoMessage(this, text);
    if (ratio >= 0)
        setPercent(ulong(qBound(0.0, ratio, 1.0) * 100));
}
void Notice::end(const QString &error, const QString &done)
{
    if (!error.isEmpty()) {
        setError(UserDefinedError);
        setErrorText(error);
    } else {
        Q_EMIT infoMessage(this, done);
    }
    emitResult();
}

Work::Work(QObject *parent) : QObject(parent), m_core(core::new_core())
{
    m_tick.setInterval(50);
    connect(&m_tick, &QTimer::timeout, this, &Work::step);
    m_dimTimer.setSingleShot(true);
    m_dimTimer.setInterval(8000);
    connect(&m_dimTimer, &QTimer::timeout, this, [this] { m_messageText.clear(); Q_EMIT changed(); });
}

void Work::enqueue(Todo u, bool queued)
{
    m_messageText.clear();
    m_error.clear();
    if (queued) {
        m_series.push_back(std::move(u));
        following();
    } else {
        m_runningJobs.push_back({u.beginning(*m_core), {}, {}});
        m_runningJobs.back().time.start();
    }
    m_tick.start();
    Q_EMIT changed();
}

void Work::following()
{
    if (m_fromQueue || m_series.empty())
        return;
    auto following = std::move(m_series.front());
    m_series.pop_front();
    auto job = following.beginning(*m_core);
    m_runningJobs.push_back({std::move(job), {}, std::move(following)});
    m_runningJobs.back().time.start();
    m_fromQueue = &*m_runningJobs.back().u;
}

void Work::cancelPack(const QByteArray &goal)
{
    for (const auto &b : m_runningJobs)
        if (b.todo.goal == goal)
            return b.u->cancel();
    if (std::erase_if(m_series, [&](const Todo &u) { return u.goal == goal; }))
        Q_EMIT packEnd(goal, false);
    Q_EMIT changed();
}

void Work::step()
{
    for (size_t i = 0; i < m_runningJobs.size();) {
        if (!m_runningJobs[i].u->status().done) {
            ++i;
            continue;
        }
        const auto b = std::move(m_runningJobs[i]);
        m_runningJobs.erase(m_runningJobs.begin() + long(i));
        if (m_fromQueue == &*b.u)
            m_fromQueue = nullptr;
        if (m_asking == &*b.u) {
            m_asking = nullptr;
            m_conflict.clear();
            Q_EMIT conflictChanged();
        }
        complete(b);
    }
    following();
    m_shown = m_packing = false;
    for (const auto &b : m_runningJobs) {
        const auto s = b.u->status();
        if (!b.todo.goal.isEmpty())
            Q_EMIT packProgress(b.todo.goal, s.phase == core::Phase::Completion ? 1 : s.phase == core::Phase::Transfer && s.total_bytes > 0 ? qreal(s.byte_count) / qreal(s.total_bytes) : 0);
        if (s.waiting && !m_asking) {
            m_asking = &*b.u;
            const auto t = b.u->conflict();
            const auto dayDate = [](qint64 c) { return QLocale().toString(QDateTime::fromSecsSinceEpoch(c), u"d. M. yyyy H:mm"_s); };
            m_conflict = {{u"label"_s, text(t.label)}, {u"folder"_s, t.folder}, {u"canReplace"_s, t.can_replace}, {u"toTrash"_s, t.to_trash},
                {u"oldSize"_s, sizeText(t.old_size)}, {u"oldDate"_s, dayDate(t.old_changed)},
                {u"newSize"_s, sizeText(t.new_size)}, {u"newDate"_s, dayDate(t.new_changed)}, {u"newer"_s, t.new_changed > t.old_changed ? 1 : t.new_changed < t.old_changed ? -1 : 0}};
            Q_EMIT conflictChanged();
        }
        if (!m_shown && !s.waiting && b.time.elapsed() > 300) {
            m_shown = true;
            m_packing = s.work == P::Packing;
            m_progress = progressDescription(s);
            m_activity = activityDescription(s);
            m_ratio = s.phase != core::Phase::Transfer ? -1 : s.total_bytes > 0 ? qreal(s.byte_count) / qreal(s.total_bytes) : s.total_entries > 0 ? qreal(s.entry_count) / qreal(s.total_entries) : -1;
        }
    }
    if (m_shown) {
        if (!m_outerNotice) {
            if (!m_tracker)
                m_tracker = new KUiServerV2JobTracker(this);
            m_outerNotice = new Notice([this] { cancelAll(); });
            m_tracker->registerJob(m_outerNotice);
        }
        // Details every third of a second, the eye cannot read more
        if (!m_lastShown.isValid() || m_lastShown.elapsed() > 300) {
            m_lastShown.start();
            m_outerNotice->reveal(m_activity, m_progress, m_ratio);
        }
    }
    if (!is_running()) {
        m_tick.stop();
        if (m_outerNotice)
            m_outerNotice->end(m_error, m_messageText);
    }
    Q_EMIT changed();
}

void Work::complete(const RunningJobs &b)
{
    const auto s = b.u->status();
    auto v = b.u->result();
    if (s.work == P::Extracting || s.work == P::Opening) {
        const bool wasWaiting = !m_lockedJobs.empty();
        bool unlocked = !b.todo.secret.empty() && !s.cancelled;
        rust::Vec<core::Fault> others;
        for (const auto &z : v.faults) {
            if (z.kind != Kind::Secret) {
                others.push_back(z);
                continue;
            }
            unlocked = false;
            const QByteArray c = bytes(z.path);
            m_passwords.remove(c);
            const WithPassword co = b.todo.withPassword ? b.todo.withPassword : [c](const core::Core &j, const std::string &h) { return j.expand(toCore({c}), h); };
            // A repeated question goes first, the user has its password at hand
            if (b.todo.wasEntered)
                m_lockedJobs.push_front({c, true, co});
            else
                m_lockedJobs.push_back({c, false, co});
        }
        v.faults = std::move(others);
        if (unlocked)
            m_passwords.insert(b.todo.archive, b.todo.secret);
        if (!m_lockedJobs.empty() && (!wasWaiting || m_lockedJobs.front().is_bad))
            Q_EMIT lockedChanged();
    }
    if (!v.faults.empty()) {
        const auto &z = v.faults[0];
        const QByteArray c = bytes(z.path);
        const QString name = QString::fromUtf8(nameFrom(c));
        QString t = name.isEmpty() ? sentence(z.kind) : tr("“%1”: %2").arg(name, sentence(z.kind));
        if (z.kind == Kind::Others && !z.description.empty())
            t += u" ("_s + text(z.description) + u')';
        if (v.faults.size() > 1)
            t += u' ' + tr("And %n more problem(s).", nullptr, int(v.faults.size()) - 1);
        reportError(t);
    }
    m_messageText = s.cancelled ? tr("Canceled") : v.count > 0 ? doneDescription(s.work, v.count, s.back) : QString();
    m_undoable = !s.back && s.work != P::Opening && (!v.created_items.empty() || (s.work == P::Trash && v.count > 0));
    m_dimTimer.start();
    QList<QByteArray> created_items;
    for (const auto &c : v.created_items)
        created_items << bytes(c.b);
    if (!b.todo.goal.isEmpty())
        Q_EMIT packEnd(b.todo.goal, created_items.contains(b.todo.goal));
    Q_EMIT done(s.work, created_items, s.back);
}

QString Work::activityDescription(const core::TaskStatus &s) const
{
    return s.back ? tr("Undoing") : s.work == P::Copying ? tr("Copying") : s.work == P::Relocate ? tr("Moving") : s.work == P::Erasing || s.work == P::Emptying ? tr("Deleting") : s.work == P::Extracting ? tr("Extracting") : s.work == P::Packing ? tr("Compressing") : s.work == P::Opening ? tr("Opening") : tr("Working");
}

QString Work::progressDescription(const core::TaskStatus &s) const
{
    if (s.phase == core::Phase::Completion)
        return tr("Finishing writing to the disk…");
    if (s.phase == core::Phase::Preparation)
        return tr("Preparing…");
    const QString co = activityDescription(s);
    QString t = s.total_bytes > 0 && (s.work == P::Copying || s.work == P::Relocate || s.work == P::Extracting || s.work == P::Packing || s.work == P::Opening) ? tr("%1 “%2”, %3 of %4").arg(co, text(s.label), sizeText(s.byte_count), sizeText(s.total_bytes))
                                   : tr("%1 “%2”, %3 of %4").arg(co, text(s.label), QLocale().toString(qulonglong(s.entry_count)), QLocale().toString(qulonglong(s.total_entries)));
    if (!m_series.empty())
        t += u", "_s + tr("%n more waiting", nullptr, int(m_series.size()));
    return t;
}

QString Work::doneDescription(P p, quint64 count, bool back) const
{
    const int n = int(qMin<quint64>(count, 1'000'000));
    if (back)
        return tr("Done");
    switch (p) {
    case P::Copying: return tr("Copied %n item(s)", nullptr, n);
    case P::Relocate: return tr("Moved %n item(s)", nullptr, n);
    case P::Trash: return tr("Moved %n item(s) to the trash", nullptr, n);
    case P::Erasing: return tr("Deleted %n item(s)", nullptr, n);
    case P::Restoring: return tr("Restored %n item(s)", nullptr, n);
    case P::Extracting: return tr("Extracted %n archive(s)", nullptr, n);
    case P::Packing: return tr("The ZIP archive is ready");
    case P::Emptying: return tr("The trash is empty");
    default: return {};
    }
}

QString Work::sentence(Kind d)
{
    switch (d) {
    case Kind::Access: return tr("You don't have permission for this.");
    case Kind::Missing: return tr("It is no longer there. It was probably moved or deleted.");
    case Kind::Exists: return tr("This name is already taken. Choose another one.");
    case Kind::Spot: return tr("There is not enough space on the disk. Free some up and try again.");
    case Kind::IntoItself: return tr("A folder can't be placed inside itself.");
    case Kind::ReadOnly: return tr("The disk is read-only.");
    case Kind::LongTitle: return tr("The name is too long.");
    case Kind::BadTitle: return tr("A name can't be empty, contain a slash or be just dots.");
    case Kind::AttachedDisk: return tr("It is a connected disk. Disconnect it first.");
    case Kind::Unsupported: return tr("This kind of item can't be copied or moved.");
    case Kind::ChangedDuring: return tr("It was changed in the meantime, the original stayed in place.");
    case Kind::TrashUnavailable: return tr("This disk has no trash. You can delete it permanently with Shift+Delete.");
    case Kind::UnknownOrigin: return tr("It is not known where it came from. Drag it to a folder instead.");
    case Kind::Busy: return tr("Another program is using it. Close it and try again.");
    case Kind::Damaged: return tr("The archive is damaged or incomplete. Try to download it again.");
    case Kind::Secret: return tr("The archive is locked with a password.");
    case Kind::Cipher: return tr("This kind of locked archive can't be opened here. Ask for a ZIP, or install an archive program from the store.");
    case Kind::NotFolder: return tr("It is not a folder.");
    default: return tr("It didn't work.");
    }
}

QVariantMap Work::locked() const
{
    if (m_lockedJobs.empty())
        return {};
    return {{u"label"_s, QString::fromUtf8(nameFrom(m_lockedJobs.front().path))}, {u"is_bad"_s, m_lockedJobs.front().is_bad}};
}

void Work::submitPassword(const QString &secret)
{
    if (m_lockedJobs.empty())
        return;
    const auto z = std::move(m_lockedJobs.front());
    m_lockedJobs.pop_front();
    withArchive(z.path, z.co, secret.toStdString(), true);
}

void Work::withArchive(const QByteArray &archive, WithPassword co, const std::string &secret, bool wasEntered)
{
    enqueue({[co, secret](const core::Core &j) { return co(j, secret); }, archive, co, secret, wasEntered}, true);
}

void Work::withoutPassword()
{
    if (m_lockedJobs.empty())
        return;
    m_lockedJobs.pop_front();
    if (!m_lockedJobs.empty())
        Q_EMIT lockedChanged();
}

void Work::reportError(const QString &t)
{
    m_error = t;
    Q_EMIT changed();
}

void Work::respond(int option, bool forAll)
{
    if (!m_asking)
        return;
    const auto *u = m_asking;
    m_asking = nullptr;
    m_conflict.clear();
    Q_EMIT conflictChanged();
    u->respond(option == 2 ? core::Choice::Replace : option == 1 ? core::Choice::KeepBoth : core::Choice::Skip, forAll);
}
void Work::cancelConflict()
{
    if (m_asking)
        m_asking->cancel();
}
void Work::cancel()
{
    for (const auto &b : m_runningJobs)
        if (b.time.elapsed() > 300)
            return b.u->cancel();
}
void Work::cancelAll()
{
    m_series.clear();
    for (const auto &b : m_runningJobs)
        b.u->cancel();
}
void Work::undo()
{
    if (canUndo())
        launch([](const core::Core &j) { return j.undo(); }, false);
}
void Work::again()
{
    if (canRedo())
        launch([](const core::Core &j) { return j.again(); }, false);
}
