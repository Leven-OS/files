// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QMimeDatabase>
#include <QObject>
#include <QRegularExpression>
#include <QUrl>

class Folder;

// Files as Open/Save dialog (leven-files --selection): one JSON line in and out
class Selection : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool is_active MEMBER m_isActive CONSTANT)
    Q_PROPERTY(bool saveOption READ saveOption CONSTANT)
    Q_PROPERTY(bool folders READ folders CONSTANT)
    Q_PROPERTY(bool more MEMBER m_more CONSTANT)
    Q_PROPERTY(QString headline MEMBER m_headline CONSTANT)
    Q_PROPERTY(QString button MEMBER m_pushButton CONSTANT)
    Q_PROPERTY(QString name MEMBER m_name CONSTANT)
    Q_PROPERTY(QStringList filters READ filters CONSTANT)
    Q_PROPERTY(int filterMode MEMBER m_filterMode WRITE setFilter NOTIFY filterChanged)
public:
    explicit Selection(Folder *folder, bool is_active, QObject *parent = nullptr);
    bool saveOption() const { return m_kind == QLatin1StringView("saveOption"); }
    bool folders() const { return m_kind == QLatin1StringView("folder") || m_kind == QLatin1StringView("saveMultiple"); }
    QStringList filters() const;
    void setFilter(int i);
    QString owner() const { return m_owner; }
    // Empty = done or waiting for overwrite confirmation, else why not
    Q_INVOKABLE QString confirm(const QString &name);
    Q_INVOKABLE void confirmOverwrite();
Q_SIGNALS:
    void filterChanged();
    void overwritePrompt(const QString &name);
private:
    struct FilterMode { QString label; QList<QRegularExpression> patterns; QStringList mime; QString suffix; };
    bool matches(const QString &name, const QString &mime) const;
    void respond(const QList<QUrl> &addresses);
    Folder *m_folder;
    QMimeDatabase m_db;
    bool m_isActive, m_more = false;
    QString m_kind, m_headline, m_pushButton, m_name, m_owner;
    QStringList m_names;
    QList<FilterMode> m_filters;
    QUrl m_destination;
    int m_filterMode = 0;
};
