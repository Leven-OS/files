// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "leven-files-core/src/lib.rs.h"
#include <QByteArray>
#include <QDateTime>
#include <QLocale>
#include <QString>
#include <QUrl>

inline const QByteArray TrashPath = QByteArrayLiteral("trash:/");

inline rust::Slice<const uint8_t> slice(const QByteArray &b) { return {reinterpret_cast<const uint8_t *>(b.constData()), size_t(b.size())}; }
inline QByteArray bytes(const rust::Vec<uint8_t> &v) { return QByteArray(reinterpret_cast<const char *>(v.data()), qsizetype(v.size())); }
inline QString text(const rust::String &s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }
inline rust::Str ruststr(const QByteArray &utf8) { return rust::Str(utf8.constData(), size_t(utf8.size())); }
inline rust::Vec<core::PathBar> toCore(const QList<QByteArray> &paths)
{
    rust::Vec<core::PathBar> v;
    for (const auto &c : paths) {
        core::PathBar x;
        for (const char z : c)
            x.b.push_back(uint8_t(z));
        v.push_back(std::move(x));
    }
    return v;
}
inline QUrl address(const QByteArray &path) { return path.startsWith('/') ? QUrl::fromEncoded("file://" + path.toPercentEncoding("/")) : QUrl::fromEncoded(path); }
inline QByteArray pathFrom(const QUrl &u) { return u.isLocalFile() ? QByteArray::fromPercentEncoding(u.path(QUrl::FullyEncoded).toLatin1()) : QByteArray(); }
// Items inside archives have their own URL scheme, other programs could not find them
inline QUrl addressInArchive(const QByteArray &path) { return QUrl::fromEncoded("archive://" + path.toPercentEncoding("/")); }
inline QByteArray pathInArchive(const QUrl &u) { return u.scheme() == QLatin1String("archive") ? QByteArray::fromPercentEncoding(u.path(QUrl::FullyEncoded).toLatin1()) : QByteArray(); }
inline QByteArray owner(const QByteArray &c) { const auto i = c.lastIndexOf('/'); return i <= 0 ? QByteArrayLiteral("/") : c.left(i); }
inline QByteArray nameFrom(const QByteArray &c) { return c.mid(c.lastIndexOf('/') + 1); }
inline QByteArray join(const QByteArray &folder, const QByteArray &name) { return name.startsWith('/') ? name : folder.endsWith('/') ? folder + name : folder + '/' + name; }
inline QString sizeText(quint64 b) { return b < 1024 ? QString::number(b) + QStringLiteral(" B") : QLocale().formattedDataSize(qint64(b), b < 1024 * 1024 ? 0 : 1, QLocale::DataSizeTraditionalFormat); }
