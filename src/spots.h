// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QObject>
#include <QSocketNotifier>
#include <QThreadPool>
#include <QVariantList>

class Drives;

class Spots : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList spots READ spots NOTIFY changed)
public:
    explicit Spots(Drives *drives, QObject *parent = nullptr);
    ~Spots() override;
    Q_INVOKABLE void attach(int spot);
    Q_INVOKABLE void eject(int spot);
    // Free space changes with every job
    void refresh() { load(); }
    QVariantList spots() const { return m_spots; }
    static QString folderIcon(const QByteArray &path);
Q_SIGNALS:
    void changed();
    void open_up(const QByteArray &path);
    void ejecting(const QByteArray &path);
private:
    void load();
    int m_fd = -1;
    Drives *m_drives;
    QVariantList m_spots;
    QThreadPool m_threads;
};
