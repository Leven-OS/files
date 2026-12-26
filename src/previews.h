// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QQuickAsyncImageProvider>
#include <QThreadPool>

// Image thumbnails shared via ~/.cache/thumbnails (freedesktop standard)
class Previews : public QQuickAsyncImageProvider
{
public:
    Previews();
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &extent) override;
    static QString previewAddress(const QByteArray &path, const QString &mime, qint64 changed, quint64 extent, int side = 256);
private:
    QThreadPool m_threads;
};
