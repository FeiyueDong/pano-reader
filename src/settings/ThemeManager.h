#pragma once

#include <QColor>
#include <QObject>
#include <QString>
#include <QVector>

class QApplication;

namespace pano {

enum class ThemeId {
    ModernLight,
    Classic,
    Warm,
    ModernDark
};

struct ThemeInfo {
    ThemeId id = ThemeId::ModernLight;
    QString key;
    QString name;
    QString description;
};

struct ThemeColors {
    QColor window;
    QColor panel;
    QColor canvas;
    QColor text;
    QColor muted;
    QColor border;
    QColor accent;
    QColor accentText;
    QColor field;
    QColor fieldFocus;
    QColor hover;
    QColor selected;
    QColor selectedText;
    QColor disabled;
    QColor error;
    QColor warning;
    QColor codeBackground;
    QColor quoteBackground;
};

struct UiMetrics {
    int controlHeight = 30;
    int iconSmall = 16;
    int iconNormal = 20;
    int iconLarge = 24;
    int radius = 4;
    int spacingSmall = 4;
    int spacingMedium = 8;
    int spacingLarge = 12;
};

class ThemeManager : public QObject
{
    Q_OBJECT

public:
    static constexpr int MinUiFontSize = 8;
    static constexpr int MaxUiFontSize = 24;
    explicit ThemeManager(QObject *parent = nullptr);

    static QVector<ThemeInfo> themes();
    static QString keyFor(ThemeId id);
    static bool fromKey(const QString &key, ThemeId *id);
    static QString displayName(ThemeId id);
    static ThemeColors colors(ThemeId id);
    static UiMetrics metrics();
    static QString styleSheet(ThemeId id);

    ThemeId currentTheme() const { return m_current; }
    int uiFontPointSize() const { return m_fontPointSize; }
    void setCurrentTheme(ThemeId id, QApplication *application = nullptr);
    void setUiFontPointSize(int points);
    void apply(QApplication *application) const;
    // Applies palette, QSS and a base font; explicit widget fonts are scaled
    // relative to the previous base so headings keep their hierarchy.
    void applyAppearance(ThemeId id, int fontPointSize, QApplication *application = nullptr);

signals:
    void themeChanged(ThemeId id);

private:
    ThemeId m_current = ThemeId::ModernLight;
    int m_fontPointSize = 11;
};

} // namespace pano
