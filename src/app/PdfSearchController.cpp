#include "app/PdfSearchController.h"

#include <QElapsedTimer>
#include <QPdfDocument>

#include "common/PerformanceTrace.h"

namespace pano {

PdfSearchController::PdfSearchController(QObject *parent)
    : QObject(parent)
{
    m_timer.setSingleShot(true);
    // Zero-delay timer yields to the event loop between slices instead of
    // reserving a 1 ms tick that can starve input events on complex pages.
    m_timer.setInterval(0);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        if (m_eager)
            advance();
        else
            collectNative();
    });
}

void PdfSearchController::start(QPdfDocument *document, const QString &query, int currentPage)
{
    clear();
    if (!document || document->status() != QPdfDocument::Status::Ready || document->pageCount() <= 0) {
        finish(State::Failed);
        return;
    }
    m_state = State::Searching;
    m_document = document;
    m_totalPages = document->pageCount();
    // resultsOnPage() is synchronous on the SDK verified for this release. The
    // eager path is still sliced with a small time budget; other versions use
    // the model's native asynchronous schedule.
    m_eager = QByteArrayView(qVersion()) == QByteArrayView("6.12.0");
    m_model = std::make_unique<QPdfSearchModel>(nullptr);
    if (m_eager) {
        const int first = qBound(0, currentPage, m_totalPages - 1);
        m_order.reserve(m_totalPages);
        m_order.append(first);
        for (int distance = 1; distance <= 2; ++distance) {
            if (first - distance >= 0)
                m_order.append(first - distance);
            if (first + distance < m_totalPages)
                m_order.append(first + distance);
        }
        for (int page = 0; page < m_totalPages; ++page) {
            if (qAbs(page - first) > 2)
                m_order.append(page);
        }
    } else {
        connect(m_model.get(), &QAbstractItemModel::rowsInserted, this, [this](const QModelIndex &, int first, int last) {
            for (int row = first; row <= last; ++row)
                m_nativeRows.append(QPersistentModelIndex(m_model->index(row, 0)));
            if (!m_timer.isActive())
                m_timer.start();
        });
        connect(m_model.get(), &QPdfSearchModel::statusChanged, this, [this](QPdfSearchModel::Status status) {
            if (status == QPdfSearchModel::Status::Finished && !m_timer.isActive())
                m_timer.start();
        });
    }
    m_model->setDocument(document);
    m_model->setSearchString(query);
    emit updated({});
    if (m_eager && m_active)
        m_timer.start();
}

void PdfSearchController::clear()
{
    m_timer.stop();
    m_nativeRows.clear();
    m_model.reset();
    m_document.clear();
    m_results.clear();
    m_order.clear();
    m_state = State::Idle;
    m_totalPages = m_processed = 0;
    m_matches = 0;
}

void PdfSearchController::stop()
{
    if (m_state == State::Searching)
        finish(State::Stopped);
}

void PdfSearchController::setActive(bool active)
{
    m_active = active;
    if (!m_eager || m_state != State::Searching)
        return;
    if (active)
        m_timer.start();
    else
        m_timer.stop();
}

void PdfSearchController::advance()
{
    if (!m_document || m_document->status() != QPdfDocument::Status::Ready
        || m_document->pageCount() != m_totalPages) {
        finish(State::Failed);
        return;
    }
    QElapsedTimer budget;
    budget.start();
    QList<int> changed;
    for (int count = 0; m_processed < m_totalPages && count < 8; ++count) {
        const int page = m_order.at(m_processed);
        PerformanceTimer timer("pdf_search_page");
        auto links = m_model->resultsOnPage(page);
        timer.finish();
        ++m_processed;
        if (!links.isEmpty()) {
            const bool firstHit = m_matches == 0;
            m_matches += links.size();
            m_results.insert(page, std::move(links));
            changed.append(page);
            if (firstHit)
                break;
        }
        if (budget.nsecsElapsed() >= 4000000)
            break;
    }
    if (m_processed == m_totalPages) {
        m_model.reset();
        m_state = State::Complete;
    }
    emit updated(changed);
    if (m_state == State::Searching && m_active)
        m_timer.start();
    if (auto *trace = PerformanceTrace::current())
        trace->duration("pdf_search_batch", budget.nsecsElapsed());
}

void PdfSearchController::collectNative()
{
    if (!m_document || m_document->status() != QPdfDocument::Status::Ready
        || m_document->pageCount() != m_totalPages) {
        finish(State::Failed);
        return;
    }
    QList<int> changed;
    const auto rows = std::exchange(m_nativeRows, {});
    for (const auto &index : rows) {
        if (!index.isValid())
            continue;
        auto link = m_model->resultAtIndex(index.row());
        auto &page = m_results[link.page()];
        if (page.isEmpty() || changed.isEmpty() || changed.constLast() != link.page())
            changed.append(link.page());
        page.append(std::move(link));
        ++m_matches;
    }
    if (m_model->status() == QPdfSearchModel::Status::Finished) {
        m_processed = m_totalPages;
        m_model.reset();
        m_state = State::Complete;
    }
    emit updated(changed);
}

void PdfSearchController::finish(State state)
{
    m_timer.stop();
    m_nativeRows.clear();
    m_model.reset();
    m_state = state;
    emit updated({});
}

} // namespace pano
