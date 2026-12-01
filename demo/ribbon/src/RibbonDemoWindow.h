#pragma once

#include <array>
#include <functional>

#include <QList>
#include <QString>

#include <SARibbonMainWindow.h>

#include "settings/ThemeManager.h"

class QAction;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QSpinBox;
class QTabWidget;
class QTreeWidget;
class QWidget;

class RibbonDemoWindow final : public SARibbonMainWindow
{
    Q_OBJECT

public:
    explicit RibbonDemoWindow();

private:
    enum class Scope { Always, Library, Reading };

    struct Document {
        QString title;
        int pageCount = 1;
        int page = 1;
        int zoom = 0;
        int layout = 0;
        int rotation = 0;
        QWidget *navigation = nullptr;
        QTreeWidget *outline = nullptr;
        QLineEdit *search = nullptr;
        QWidget *inspector = nullptr;
        QLabel *pageNumber = nullptr;
        QLabel *pageSummary = nullptr;
    };

    QAction *command(const char *id, const QString &text, const char *icon,
                     Scope scope = Scope::Always, std::function<void()> handler = {});
    void buildWorkspace();
    QWidget *buildDocument(Document &document);
    void buildFilePage();
    void buildLibraryPage();
    void buildReadingPage();
    void buildAnnotationPage();
    void buildNotesPage();
    void buildRibbonControls();
    void syncWorkspace();
    void setPage(int page);
    void toggleFullscreen();
    void applyAppearance();

    Document *activeDocument();
    pano::ThemeManager m_theme;
    pano::ThemeId m_themeId = pano::ThemeId::ModernLight;
    bool m_useBuiltinTheme = false;
    int m_fontSize = 11;
    Qt::WindowStates m_windowedState{};
    std::array<Document, 2> m_documents{};
    QList<QAction *> m_libraryCommands;
    QList<QAction *> m_readingCommands;
    QList<QAction *> m_layoutActions;
    QListWidget *m_books = nullptr;
    QTabWidget *m_workspace = nullptr;
    QSpinBox *m_pageInput = nullptr;
    QComboBox *m_zoomInput = nullptr;
    QLabel *m_context = nullptr;
    QAction *m_previous = nullptr;
    QAction *m_next = nullptr;
    QAction *m_layoutMenu = nullptr;
    QAction *m_tool = nullptr;
    QAction *m_exitFullscreen = nullptr;
    QWidget *m_colors = nullptr;
};
