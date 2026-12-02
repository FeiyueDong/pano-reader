#include "common/PerformanceTrace.h"

#include <QJsonArray>
#include <algorithm>

namespace pano {

namespace {

thread_local PerformanceTrace *activeTrace = nullptr;
constexpr qsizetype SampleLimit = 4096;

QJsonObject distribution(QVector<qint64> values, double divisor, qint64 dropped)
{
    QJsonArray samples;
    for (const auto value : std::as_const(values))
        samples.append(double(value) / divisor);
    std::sort(values.begin(), values.end());
    const qsizetype n = values.size();
    const double median = (double(values[(n - 1) / 2]) + double(values[n / 2])) / (2 * divisor);
    return {{QStringLiteral("n"), n}, {QStringLiteral("dropped"), dropped},
        {QStringLiteral("median"), median},
        {QStringLiteral("p95"), n >= 20 ? QJsonValue(double(values[(n * 95 + 99) / 100 - 1]) / divisor)
                                        : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("max"), double(values.last()) / divisor}, {QStringLiteral("samples"), samples}};
}

} // namespace

PerformanceTrace::PerformanceTrace()
    : m_previous(activeTrace)
{
    activeTrace = this;
}

PerformanceTrace::~PerformanceTrace()
{
    activeTrace = m_previous;
}

PerformanceTrace *PerformanceTrace::current()
{
    return activeTrace;
}

void PerformanceTrace::count(const char *metric, qint64 amount)
{
    if (activeTrace)
        activeTrace->m_counts[metric] += amount;
}

void PerformanceTrace::observe(const char *metric, qint64 value)
{
    if (!activeTrace)
        return;
    auto &samples = activeTrace->m_observations[metric];
    if (samples.size() < SampleLimit)
        samples.append(value);
    else
        ++activeTrace->m_dropped[metric];
}

void PerformanceTrace::duration(const char *metric, qint64 nanoseconds)
{
    auto &samples = m_durations[metric];
    if (samples.size() < SampleLimit)
        samples.append(nanoseconds);
    else
        ++m_dropped[metric];
}

QJsonObject PerformanceTrace::result() const
{
    QJsonObject durations;
    for (auto it = m_durations.cbegin(); it != m_durations.cend(); ++it)
        durations.insert(QString::fromLatin1(it.key()), distribution(it.value(), 1e6, m_dropped.value(it.key())));
    QJsonObject observations;
    for (auto it = m_observations.cbegin(); it != m_observations.cend(); ++it)
        observations.insert(QString::fromLatin1(it.key()), distribution(it.value(), 1.0, m_dropped.value(it.key())));
    QJsonObject counts;
    for (auto it = m_counts.cbegin(); it != m_counts.cend(); ++it)
        counts.insert(QString::fromLatin1(it.key()), it.value());
    return {{QStringLiteral("durations_ms"), durations}, {QStringLiteral("observations"), observations},
        {QStringLiteral("counts"), counts}};
}

PerformanceTimer::PerformanceTimer(const char *metric)
    : m_trace(PerformanceTrace::current()), m_metric(metric)
{
    if (m_trace)
        m_timer.start();
}

void PerformanceTimer::finish()
{
    if (!m_trace)
        return;
    m_trace->duration(m_metric, m_timer.nsecsElapsed());
    m_trace = nullptr;
}

} // namespace pano
