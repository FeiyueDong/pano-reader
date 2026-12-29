#include "app/IconManager.h"

#include <QApplication>
#include <QImage>
#include <QFile>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QSvgRenderer>

namespace pano {

IconManager *IconManager::instance()
{
    static IconManager manager;
    return &manager;
}

IconManager::IconManager(QObject *parent)
    : QObject(parent)
    , m_foreground(QColor(QStringLiteral("#6b7280")))
{
}

QString IconManager::cacheKey(const QString &name, const QColor &color, int size) const
{
    return QStringLiteral("%1|%2|%3").arg(name, color.name(QColor::HexArgb)).arg(size);
}

QIcon IconManager::icon(const QString &name, int size)
{
    return icon(name, m_foreground, size);
}

QIcon IconManager::icon(const QString &name, const QColor &color, int size)
{
    const QString key = cacheKey(name, color, size);
    const auto cached = m_cache.constFind(key);
    if (cached != m_cache.constEnd())
        return cached.value();

    QSvgRenderer renderer;
    const bool tintable = QFile::exists(QStringLiteral(":/icons/icons/lucide/%1.svg").arg(name));
    if (tintable)
        renderer.load(QStringLiteral(":/icons/icons/lucide/%1.svg").arg(name));
    else
        renderer.load(QStringLiteral(":/icons/icons/pano/%1.svg").arg(name));
    if (!renderer.isValid())
        return QIcon();

    auto render = [&](const QColor &tint, qreal opacity) {
        const int scale = 2;
        QImage image(size * scale, size * scale, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setOpacity(opacity);
        renderer.render(&painter, QRectF(0, 0, size * scale, size * scale));
        if (tintable) {
            painter.setOpacity(1.0);
            painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
            painter.fillRect(image.rect(), tint);
        }
        painter.end();
        image.setDevicePixelRatio(scale);
        return QPixmap::fromImage(image);
    };

    QIcon result;
    // Brand SVGs under pano/ keep their original colours; only the Lucide
    // glyph subset is tinted with the theme foreground colour.
    result.addPixmap(render(color, 1.0), QIcon::Normal);
    result.addPixmap(render(color, 0.40), QIcon::Disabled);
    result.addPixmap(render(color, 0.90), QIcon::Selected);
    m_cache.insert(key, result);
    return result;
}

void IconManager::setForeground(const QColor &color)
{
    if (!color.isValid() || color == m_foreground)
        return;
    m_foreground = color;
    m_cache.clear();
    emit iconsChanged();
}

void IconManager::clearCache()
{
    m_cache.clear();
    emit iconsChanged();
}

} // namespace pano
