#pragma once

#include <QCache>
#include <QHash>
#include <QPixmap>
#include <QSet>
#include <QThreadPool>

#include <functional>

namespace pano {

class LibraryCoverCache : public QObject
{
public:
    struct Key {
        QString bookId;
        QString path;
        quint64 generation = 0;
        quint64 revision = 0;
        qint64 fileBytes = -1;
        qint64 modifiedMs = 0;
        QSize pixels;
        qreal dpr = 1;

        bool operator==(const Key &) const = default;
        friend size_t qHash(const Key &key, size_t seed = 0)
        {
            return qHashMulti(seed, key.bookId, key.path, key.generation, key.revision, key.fileBytes, key.modifiedMs,
                              key.pixels.width(), key.pixels.height(), key.dpr);
        }
    };

    using Updated = std::function<void(const Key &)>;
    explicit LibraryCoverCache(Updated updated);
    ~LibraryCoverCache() override;

    void setRequests(const QList<Key> &requests);
    void invalidate(const QString &bookId);
    void clear();
    const QPixmap *pixmap(const Key &key) const { return m_cache.object(key); }
    bool contains(const Key &key) const { return m_cache.contains(key); }

private:
    void startAvailable();
    void finish(const Key &key, const QImage &image, qint64 decodeNs);

    static constexpr qsizetype Budget = 32 * 1024 * 1024;
    static constexpr int Workers = 2;
    QCache<Key, QPixmap> m_cache{Budget};
    QThreadPool m_pool;
    QList<Key> m_pending;
    QSet<Key> m_requested;
    QSet<Key> m_running;
    Updated m_updated;
};

} // namespace pano
