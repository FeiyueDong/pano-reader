#include "app/LibraryCoverCache.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>

#include "common/PerformanceTrace.h"

namespace pano {

namespace {

QImage readCover(const LibraryCoverCache::Key &key)
{
    constexpr qint64 MaxBytes = 32 * 1024 * 1024;
    constexpr qint64 MaxPixels = 24000000;
#ifdef Q_OS_WIN
    constexpr auto pathCase = Qt::CaseInsensitive;
#else
    constexpr auto pathCase = Qt::CaseSensitive;
#endif
    const QFileInfo before(key.path);
    if (before.isSymLink() || !before.isFile() || before.size() > MaxBytes
        || before.size() != key.fileBytes || before.lastModified().toMSecsSinceEpoch() != key.modifiedMs
        || before.canonicalFilePath().compare(before.absoluteFilePath(), pathCase) != 0)
        return {};
    QFile file(key.path);
    if (!file.open(QIODevice::ReadOnly) || file.size() != before.size())
        return {};
    QImageReader reader(&file, "png");
    const QSize source = reader.size();
    if (!source.isValid() || source.isEmpty() || qint64(source.width()) * source.height() > MaxPixels)
        return {};
    const QSize scaled = source.scaled(key.pixels, Qt::KeepAspectRatio);
    reader.setScaledSize(scaled.expandedTo(QSize(1, 1)));
    QImage image = reader.read();
    const QFileInfo after(key.path);
    if (image.isNull() || after.isSymLink() || after.canonicalFilePath().compare(before.canonicalFilePath(), pathCase) != 0
        || after.size() != before.size() || after.lastModified() != before.lastModified())
        return {};
    return image.width() > key.pixels.width() || image.height() > key.pixels.height()
        ? image.scaled(key.pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation) : image;
}

} // namespace

LibraryCoverCache::LibraryCoverCache(Updated updated)
    : m_updated(std::move(updated))
{
    m_pool.setMaxThreadCount(Workers);
}

LibraryCoverCache::~LibraryCoverCache()
{
    // Jobs only own their request and image. Join them while this context can
    // still receive queued calls, which QObject removes on destruction.
    m_pool.waitForDone();
}

void LibraryCoverCache::clear()
{
    m_cache.clear();
    setRequests({});
}

void LibraryCoverCache::invalidate(const QString &bookId)
{
    m_requested.removeIf([&](const Key &key) { return key.bookId == bookId; });
    m_pending.removeIf([&](const Key &key) { return key.bookId == bookId; });
    for (const auto &key : m_cache.keys()) {
        if (key.bookId == bookId)
            m_cache.remove(key);
    }
}

void LibraryCoverCache::setRequests(const QList<Key> &requests)
{
    m_requested.clear();
    m_pending.clear();
    for (const auto &key : requests) {
        if (key.path.isEmpty() || m_requested.contains(key))
            continue;
        m_requested.insert(key);
        if (m_cache.object(key))
            PerformanceTrace::count("library_cover_hits");
        else if (!m_running.contains(key))
            m_pending.append(key);
    }
    PerformanceTrace::observe("library_cover_queue_size", m_pending.size());
    startAvailable();
}

void LibraryCoverCache::startAvailable()
{
    while (m_running.size() < Workers && !m_pending.isEmpty()) {
        const Key key = m_pending.takeFirst();
        m_running.insert(key);
        PerformanceTrace::count("library_cover_misses");
        m_pool.start([this, key] {
            QElapsedTimer timer;
            timer.start();
            const QImage image = readCover(key);
            const qint64 elapsed = timer.nsecsElapsed();
            QMetaObject::invokeMethod(this, [this, key, image, elapsed] {
                finish(key, image, elapsed);
            }, Qt::QueuedConnection);
        });
    }
}

void LibraryCoverCache::finish(const Key &key, const QImage &image, qint64 decodeNs)
{
    m_running.remove(key);
    PerformanceTrace::count("library_cover_decodes");
    if (image.isNull())
        PerformanceTrace::count("library_cover_decode_failures");
    if (auto *trace = PerformanceTrace::current())
        trace->duration("library_cover_decode", decodeNs);
    if (image.isNull()) {
        // A transient failure (for example the cover being atomically replaced)
        // must not be cached as a ready, permanently empty cover.  Forgetting
        // the request lets a later view update try again.
        PerformanceTrace::count("library_cover_decode_failures");
        m_requested.remove(key);
        m_updated(key);
        startAvailable();
        return;
    }
    if (m_requested.contains(key)) {
        auto *converted = new QPixmap(QPixmap::fromImage(image));
        if (!converted->isNull())
            converted->setDevicePixelRatio(key.dpr);
        const qsizetype bytes = qsizetype(converted->width()) * converted->height() * converted->depth() / 8;
        const auto entriesBefore = m_cache.size();
        m_cache.insert(key, converted, bytes + 256);
        PerformanceTrace::count("library_cover_evictions", entriesBefore + 1 - m_cache.size());
        PerformanceTrace::observe("library_cover_cache_cost_bytes", m_cache.totalCost());
        m_updated(key);
    } else {
        PerformanceTrace::count("library_cover_stale_results");
    }
    startAvailable();
}

} // namespace pano
