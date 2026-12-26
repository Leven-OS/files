// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "previews.h"
#include "conversions.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QSaveFile>
#include <QStandardPaths>
#include <atomic>

using namespace Qt::StringLiterals;

namespace {
constexpr quint64 MaxFile = 200ull << 20;

class Answer : public QQuickImageResponse, public QRunnable
{
public:
    Answer(const QByteArray &path, qint64 changed, int side) : m_path(path), m_changed(changed), Side(side) { setAutoDelete(false); }
    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_picture); }
    QString errorString() const override { return m_picture.isNull() ? u"no thumbnail"_s : QString(); }
    void cancel() override { m_enough = true; }
    void run() override
    {
        if (!m_enough)
            load();
        Q_EMIT finished();
    }
private:
    void load()
    {
        const QByteArray uri = "file://" + m_path.toPercentEncoding("/!$&'()*+,:=@");
        const QString folder = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + (Side > 256 ? u"/thumbnails/x-large"_s : u"/thumbnails/large"_s);
        const QString saved = folder + u'/' + QString::fromLatin1(QCryptographicHash::hash(uri, QCryptographicHash::Md5).toHex()) + u".png"_s;
        const QString time = QString::number(m_changed);
        QImageReader finished(saved);
        if (finished.canRead() && finished.text(u"Thumb::MTime"_s) == time && finished.read(&m_picture))
            return;
        QImageReader r(QFile::decodeName(m_path));
        r.setAutoTransform(true);
        const QSize s = r.size();
        if (s.isValid() && (s.width() > Side || s.height() > Side))
            r.setScaledSize(s.scaled(Side, Side, Qt::KeepAspectRatio).expandedTo({1, 1}));
        m_picture = r.read();
        if (m_picture.isNull() || m_enough)
            return;
        if (m_picture.width() > Side || m_picture.height() > Side)
            m_picture = m_picture.scaled(Side, Side, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        // Small images are not cached, they load just as fast
        if (!s.isValid() || (s.width() <= Side && s.height() <= Side) || m_path.startsWith(QFile::encodeName(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation))))
            return;
        QDir().mkpath(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QSaveFile f(saved);
        if (!f.open(QFile::WriteOnly))
            return;
        f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
        QImageWriter w(&f, "png");
        w.setText(u"Thumb::URI"_s, QString::fromLatin1(uri));
        w.setText(u"Thumb::MTime"_s, time);
        w.setText(u"Software"_s, u"" PROJECT_ID ""_s);
        if (w.write(m_picture))
            f.commit();
    }
    QByteArray m_path;
    qint64 m_changed;
    // 256 or 512, the standard knows no other sizes
    const int Side;
    QImage m_picture;
    std::atomic_bool m_enough = false;
};
}

Previews::Previews()
{
    m_threads.setMaxThreadCount(qMax(1, QThread::idealThreadCount() / 3));
    m_threads.setThreadPriority(QThread::LowPriority);
}
QQuickImageResponse *Previews::requestImageResponse(const QString &id, const QSize &)
{
    const auto parts = id.split(u'/');
    auto *o = new Answer(QByteArray::fromHex(parts.value(0).toLatin1()), parts.value(1).toLongLong(), parts.value(2) == u"512" ? 512 : 256);
    m_threads.start(o);
    return o;
}
QString Previews::previewAddress(const QByteArray &path, const QString &mime, qint64 changed, quint64 extent, int side)
{
    static const QList<QByteArray> supported = QImageReader::supportedMimeTypes();
    if (!mime.startsWith(u"image/"_s) || extent == 0 || extent > MaxFile || !supported.contains(mime.toLatin1()))
        return {};
    return u"image://preview/%1/%2/%3"_s.arg(QString::fromLatin1(path.toHex())).arg(changed).arg(side);
}
