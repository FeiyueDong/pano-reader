#pragma once

#include <QMap>
#include <QPdfSearchModel>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QTimer>

#include <memory>

namespace pano {

class PdfSearchController : public QObject
{
    Q_OBJECT

public:
    enum class State { Idle, Searching, Complete, Stopped, Failed };

    explicit PdfSearchController(QObject *parent = nullptr);
    void start(QPdfDocument *document, const QString &query, int currentPage);
    void clear();
    void stop();
    void setActive(bool active);

    State state() const { return m_state; }
    int totalPages() const { return m_totalPages; }
    int processedPages() const { return m_processed; }
    qsizetype matchCount() const { return m_matches; }
    const QMap<int, QList<QPdfLink>> &matches() const { return m_results; }

signals:
    void updated(const QList<int> &pages);

private:
    void advance();
    void collectNative();
    void finish(State state);

    QTimer m_timer;
    QPointer<QPdfDocument> m_document;
    std::unique_ptr<QPdfSearchModel> m_model;
    QList<int> m_order;
    QMap<int, QList<QPdfLink>> m_results;
    QList<QPersistentModelIndex> m_nativeRows;
    State m_state = State::Idle;
    int m_totalPages = 0;
    int m_processed = 0;
    qsizetype m_matches = 0;
    bool m_active = true;
    bool m_eager = false;
};

} // namespace pano
