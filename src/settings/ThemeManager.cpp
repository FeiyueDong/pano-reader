#include "settings/ThemeManager.h"

#include "app/IconManager.h"

#include <QApplication>
#include <QPalette>
#include <QStyle>
#include <QWidget>

namespace pano {

namespace {

QString styled(const ThemeColors &c, const UiMetrics &m)
{
    const QString qss = QStringLiteral(R"(
* { outline: 0; }
QMainWindow, QDialog { background: $WINDOW$; color: $TEXT$; }
QWidget { color: $TEXT$; }
QMenuBar { background: $PANEL$; color: $TEXT$; border-bottom: 1px solid $BORDER$; }
QMenuBar::item { padding: 4px 9px; background: transparent; border-radius: $RADIUS$; }
QMenuBar::item:selected { background: $HOVER$; }
QMenu { background: $PANEL$; color: $TEXT$; border: 1px solid $BORDER$; padding: 4px; }
QMenu::item { padding: 5px 26px 5px 24px; border-radius: $RADIUS$; }
QMenu::item:selected { background: $SELECTED$; color: $SELECTEDTEXT$; }
QMenu::separator { height: 1px; background: $BORDER$; margin: 4px 8px; }
QToolBar { background: $PANEL$; border: 0; spacing: $SMALL$; padding: 2px 4px; }
QToolBar::separator { width: 1px; background: $BORDER$; margin: 4px 5px; }
QToolButton { background: transparent; border: 1px solid transparent; border-radius: $RADIUS$;
              padding: 3px; min-width: 24px; min-height: 24px; }
QToolButton:hover { background: $HOVER$; border-color: $BORDER$; }
QToolButton:pressed { background: $SELECTED$; }
QToolButton:checked { background: $SELECTED$; border-color: $SELECTED$; }
QToolButton:checked:hover { background: $ACCENT$; }
QToolButton:disabled { color: $DISABLED$; }
QToolButton::menu-indicator { image: none; width: 0px; }
QPushButton { background: $FIELD$; color: $TEXT$; border: 1px solid $BORDER$;
              border-radius: $RADIUS$; padding: 4px 12px; min-height: 22px; }
QPushButton:hover { background: $HOVER$; border-color: $ACCENT$; }
QPushButton:pressed { background: $SELECTED$; }
QPushButton:default { border-color: $ACCENT$; }
QPushButton:disabled { color: $DISABLED$; background: $WINDOW$; }
QLineEdit, QPlainTextEdit, QTextEdit, QTextBrowser, QComboBox, QSpinBox, QDoubleSpinBox {
    background: $FIELD$; color: $TEXT$; border: 1px solid $BORDER$; border-radius: $RADIUS$;
    padding: 3px 6px; selection-background-color: $SELECTED$; selection-color: $SELECTEDTEXT$; }
QLineEdit:focus, QPlainTextEdit:focus, QTextEdit:focus, QTextBrowser:focus, QComboBox:focus,
QSpinBox:focus, QDoubleSpinBox:focus { border-color: $FOCUS$; }
QComboBox QAbstractItemView { background: $PANEL$; color: $TEXT$; border: 1px solid $BORDER$;
    selection-background-color: $SELECTED$; selection-color: $SELECTEDTEXT$; outline: 0; }
QSpinBox::up-button, QDoubleSpinBox::up-button, QSpinBox::down-button,
QDoubleSpinBox::down-button { width: 16px; border: 0; background: transparent; }
QCheckBox, QRadioButton { spacing: 6px; }
QTabWidget::pane { border: 1px solid $BORDER$; background: $PANEL$; }
QTabBar::tab { background: $WINDOW$; color: $MUTED$; border: 1px solid $BORDER$;
    border-bottom: 0; padding: 6px 13px; margin-right: 2px;
    border-top-left-radius: $RADIUS$; border-top-right-radius: $RADIUS$; }
QTabBar::tab:hover { background: $HOVER$; color: $TEXT$; }
QTabBar::tab:selected { background: $PANEL$; color: $TEXT$; border-color: $ACCENT$; }
QTreeWidget, QTreeView, QListWidget, QListView, QTableWidget {
    background: $PANEL$; alternate-background-color: $WINDOW$; color: $TEXT$;
    border: 1px solid $BORDER$; outline: 0; }
QTreeView::item, QListView::item, QListWidget::item { padding: 4px; border-radius: $RADIUS$; }
QTreeView#readerOutline::item, QTreeWidget#noteTree::item { padding: 4px 1px; }
QTreeView::item:hover, QListView::item:hover, QListWidget::item:hover { background: $HOVER$; }
QTreeView::item:selected, QListView::item:selected, QListWidget::item:selected {
    background: $SELECTED$; color: $SELECTEDTEXT$; }
QListWidget#libraryBooks { background: $WINDOW$; border-radius: $RADIUS$; padding: 4px; }
QListWidget#libraryBooks::item { background: $PANEL$; border: 1px solid $BORDER$;
    border-radius: $RADIUS$; margin: 3px; padding: 3px; }
QListWidget#libraryBooks::item:hover { background: $HOVER$; border-color: $FOCUS$; }
QListWidget#libraryBooks::item:selected { background: $SELECTED$; color: $SELECTEDTEXT$; }
QToolButton#libraryFilterToggle:checked, QStatusBar QToolButton:checked {
    background: $HOVER$; color: $TEXT$; border-color: $FOCUS$; }
QHeaderView::section { background: $WINDOW$; color: $TEXT$; border: 0;
    border-bottom: 1px solid $BORDER$; padding: 5px; }
QGroupBox { border: 1px solid $BORDER$; border-radius: $RADIUS$; margin-top: 12px;
    padding: 10px 6px 6px 6px; }
QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 5px; color: $MUTED$; }
QSplitter::handle { background: $BORDER$; }
QSplitter::handle:horizontal { width: 1px; }
QSplitter::handle:vertical { height: 1px; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: $BORDER$; min-height: 28px; border-radius: 5px; margin: 2px; }
QScrollBar::handle:vertical:hover { background: $MUTED$; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
QScrollBar::handle:horizontal { background: $BORDER$; min-width: 28px; border-radius: 5px; margin: 2px; }
QScrollBar::handle:horizontal:hover { background: $MUTED$; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QStatusBar { background: $PANEL$; color: $MUTED$; border-top: 1px solid $BORDER$; }
QStatusBar::item { border: 0; }
QToolTip { background: $PANEL$; color: $TEXT$; border: 1px solid $BORDER$; padding: 4px 6px; }
QLabel[role="muted"] { color: $MUTED$; }
QLabel[role="error"] { color: $ERROR$; }
QLabel[role="warning"] { color: $WARNING$; }
QWidget[role="canvas"] { background: $CANVAS$; }
QWidget[role="panel"] { background: $PANEL$; }
QFrame[role="divider"] { background: $BORDER$; max-height: 1px; }
)");
    QString out = qss;
    out.replace(QStringLiteral("$WINDOW$"), c.window.name());
    out.replace(QStringLiteral("$PANEL$"), c.panel.name());
    out.replace(QStringLiteral("$CANVAS$"), c.canvas.name());
    out.replace(QStringLiteral("$TEXT$"), c.text.name());
    out.replace(QStringLiteral("$MUTED$"), c.muted.name());
    out.replace(QStringLiteral("$BORDER$"), c.border.name());
    out.replace(QStringLiteral("$ACCENT$"), c.accent.name());
    out.replace(QStringLiteral("$SELECTED$"), c.selected.name());
    out.replace(QStringLiteral("$SELECTEDTEXT$"), c.selectedText.name());
    out.replace(QStringLiteral("$FIELD$"), c.field.name());
    out.replace(QStringLiteral("$FOCUS$"), c.fieldFocus.name());
    out.replace(QStringLiteral("$HOVER$"), c.hover.name());
    out.replace(QStringLiteral("$DISABLED$"), c.disabled.name());
    out.replace(QStringLiteral("$ERROR$"), c.error.name());
    out.replace(QStringLiteral("$WARNING$"), c.warning.name());
    out.replace(QStringLiteral("$RADIUS$"), QString::number(m.radius));
    out.replace(QStringLiteral("$SMALL$"), QString::number(m.spacingSmall));
    return out;
}

QPalette paletteFor(const ThemeColors &c)
{
    QPalette p;
    p.setColor(QPalette::Window, c.window);
    p.setColor(QPalette::WindowText, c.text);
    p.setColor(QPalette::Base, c.field);
    p.setColor(QPalette::AlternateBase, c.window);
    p.setColor(QPalette::Text, c.text);
    p.setColor(QPalette::Button, c.panel);
    p.setColor(QPalette::ButtonText, c.text);
    p.setColor(QPalette::Highlight, c.selected);
    p.setColor(QPalette::HighlightedText, c.selectedText);
    p.setColor(QPalette::Mid, c.border);
    p.setColor(QPalette::Midlight, c.hover);
    p.setColor(QPalette::Dark, c.border);
    p.setColor(QPalette::Light, c.panel);
    p.setColor(QPalette::PlaceholderText, c.muted);
    p.setColor(QPalette::ToolTipBase, c.panel);
    p.setColor(QPalette::ToolTipText, c.text);
    p.setColor(QPalette::Link, c.accent);
    p.setColor(QPalette::LinkVisited, c.accent);
    p.setColor(QPalette::Disabled, QPalette::Text, c.disabled);
    p.setColor(QPalette::Disabled, QPalette::WindowText, c.disabled);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, c.disabled);
    return p;
}

} // namespace

ThemeManager::ThemeManager(QObject *parent)
    : QObject(parent)
{
}

QVector<ThemeInfo> ThemeManager::themes()
{
    return {
        {ThemeId::ModernLight, QStringLiteral("modern-light"), QStringLiteral("现代浅色"),
         QStringLiteral("清爽的中性浅色界面，适合白天阅读。")},
        {ThemeId::Classic, QStringLiteral("classic"), QStringLiteral("经典"),
         QStringLiteral("接近传统桌面应用的灰蓝配色。")},
        {ThemeId::Warm, QStringLiteral("warm"), QStringLiteral("暖色"),
         QStringLiteral("低对比暖色纸张感，适合长时间阅读。")},
        {ThemeId::ModernDark, QStringLiteral("modern-dark"), QStringLiteral("现代深色"),
         QStringLiteral("低亮度深色界面，适合夜间。")},
    };
}

QString ThemeManager::keyFor(ThemeId id)
{
    for (const ThemeInfo &info : themes()) {
        if (info.id == id)
            return info.key;
    }
    return QStringLiteral("modern-light");
}

bool ThemeManager::fromKey(const QString &key, ThemeId *id)
{
    for (const ThemeInfo &info : themes()) {
        if (info.key == key) {
            if (id)
                *id = info.id;
            return true;
        }
    }
    return false;
}

QString ThemeManager::displayName(ThemeId id)
{
    for (const ThemeInfo &info : themes()) {
        if (info.id == id)
            return info.name;
    }
    return QStringLiteral("现代浅色");
}

ThemeColors ThemeManager::colors(ThemeId id)
{
    ThemeColors c;
    switch (id) {
    case ThemeId::Classic:
        c.window = QColor(QStringLiteral("#E4E8ED"));
        c.panel = QColor(QStringLiteral("#F4F5F7"));
        c.canvas = QColor(QStringLiteral("#CFD6DF"));
        c.text = QColor(QStringLiteral("#334155"));
        c.muted = QColor(QStringLiteral("#64748B"));
        c.border = QColor(QStringLiteral("#B6C0CD"));
        c.accent = QColor(QStringLiteral("#477EB8"));
        c.accentText = QColor(QStringLiteral("#FFFFFF"));
        c.field = QColor(QStringLiteral("#FFFFFF"));
        c.fieldFocus = c.accent;
        c.hover = QColor(QStringLiteral("#DCE4EE"));
        c.selected = QColor(QStringLiteral("#477EB8"));
        c.selectedText = QColor(QStringLiteral("#FFFFFF"));
        c.disabled = QColor(QStringLiteral("#94A3B8"));
        c.error = QColor(QStringLiteral("#B42318"));
        c.warning = QColor(QStringLiteral("#B54708"));
        c.codeBackground = QColor(QStringLiteral("#E9EDF2"));
        c.quoteBackground = QColor(QStringLiteral("#EEF2F6"));
        break;
    case ThemeId::Warm:
        c.window = QColor(QStringLiteral("#EEE6DA"));
        c.panel = QColor(QStringLiteral("#FAF5EC"));
        c.canvas = QColor(QStringLiteral("#DED6C9"));
        c.text = QColor(QStringLiteral("#51463A"));
        c.muted = QColor(QStringLiteral("#7C6A55"));
        c.border = QColor(QStringLiteral("#D5C6B1"));
        c.accent = QColor(QStringLiteral("#9A7956"));
        c.accentText = QColor(QStringLiteral("#FFFFFF"));
        c.field = QColor(QStringLiteral("#FFFCF6"));
        c.fieldFocus = c.accent;
        c.hover = QColor(QStringLiteral("#E7DAC9"));
        c.selected = QColor(QStringLiteral("#9A7956"));
        c.selectedText = QColor(QStringLiteral("#FFFFFF"));
        c.disabled = QColor(QStringLiteral("#A38F78"));
        c.error = QColor(QStringLiteral("#A33A2B"));
        c.warning = QColor(QStringLiteral("#9A6700"));
        c.codeBackground = QColor(QStringLiteral("#F0E7DA"));
        c.quoteBackground = QColor(QStringLiteral("#F4EBDD"));
        break;
    case ThemeId::ModernDark:
        c.window = QColor(QStringLiteral("#20242B"));
        c.panel = QColor(QStringLiteral("#282D35"));
        c.canvas = QColor(QStringLiteral("#181C22"));
        c.text = QColor(QStringLiteral("#D7DCE4"));
        c.muted = QColor(QStringLiteral("#98A2B3"));
        c.border = QColor(QStringLiteral("#414955"));
        c.accent = QColor(QStringLiteral("#7CA8E0"));
        c.accentText = QColor(QStringLiteral("#152033"));
        c.field = QColor(QStringLiteral("#2E3440"));
        c.fieldFocus = c.accent;
        c.hover = QColor(QStringLiteral("#343C48"));
        c.selected = QColor(QStringLiteral("#3B5F8A"));
        c.selectedText = QColor(QStringLiteral("#FFFFFF"));
        c.disabled = QColor(QStringLiteral("#667085"));
        c.error = QColor(QStringLiteral("#F97066"));
        c.warning = QColor(QStringLiteral("#FDB022"));
        c.codeBackground = QColor(QStringLiteral("#242A32"));
        c.quoteBackground = QColor(QStringLiteral("#2B313A"));
        break;
    case ThemeId::ModernLight:
    default:
        c.window = QColor(QStringLiteral("#F3F5F7"));
        c.panel = QColor(QStringLiteral("#FFFFFF"));
        c.canvas = QColor(QStringLiteral("#E2E6EB"));
        c.text = QColor(QStringLiteral("#344054"));
        c.muted = QColor(QStringLiteral("#667085"));
        c.border = QColor(QStringLiteral("#D5DBE3"));
        c.accent = QColor(QStringLiteral("#477EB8"));
        c.accentText = QColor(QStringLiteral("#FFFFFF"));
        c.field = QColor(QStringLiteral("#FFFFFF"));
        c.fieldFocus = c.accent;
        c.hover = QColor(QStringLiteral("#E8EEF7"));
        c.selected = QColor(QStringLiteral("#477EB8"));
        c.selectedText = QColor(QStringLiteral("#FFFFFF"));
        c.disabled = QColor(QStringLiteral("#98A2B3"));
        c.error = QColor(QStringLiteral("#B42318"));
        c.warning = QColor(QStringLiteral("#B54708"));
        c.codeBackground = QColor(QStringLiteral("#F2F4F7"));
        c.quoteBackground = QColor(QStringLiteral("#F8FAFC"));
        break;
    }
    return c;
}

UiMetrics ThemeManager::metrics()
{
    return UiMetrics();
}

QString ThemeManager::styleSheet(ThemeId id)
{
    return styled(colors(id), metrics());
}

void ThemeManager::setCurrentTheme(ThemeId id, QApplication *application)
{
    applyAppearance(id, m_fontPointSize, application);
}

void ThemeManager::setUiFontPointSize(int points)
{
    m_fontPointSize = qBound(MinUiFontSize, points, MaxUiFontSize);
}

void ThemeManager::applyAppearance(ThemeId id, int fontPointSize, QApplication *application)
{
    if (!application)
        application = qobject_cast<QApplication *>(QApplication::instance());
    if (!application)
        return;

    m_current = id;
    setUiFontPointSize(fontPointSize);
    const ThemeColors c = colors(id);

    QFont baseFont = application->font();
    baseFont.setPointSize(m_fontPointSize);
    application->setFont(baseFont);
    application->setPalette(paletteFor(c));
    application->setStyleSheet(styleSheet(id));

    // Icons use a neutral mid-tone so existing QAction/QIcon instances remain
    // legible when switching between light and dark themes.
    emit themeChanged(id);
}

void ThemeManager::apply(QApplication *application) const
{
    if (!application)
        application = qobject_cast<QApplication *>(QApplication::instance());
    if (!application)
        return;
    const ThemeColors c = colors(m_current);
    application->setPalette(paletteFor(c));
    application->setStyleSheet(styleSheet(m_current));
}

} // namespace pano
