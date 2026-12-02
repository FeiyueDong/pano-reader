#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QVector>

namespace pano {

// The diagnostic driver installs one trace per measured thread. Normal
// application execution has no collector and performs no timing or logging.
class PerformanceTrace
{
public:
    PerformanceTrace();
    ~PerformanceTrace();
    PerformanceTrace(const PerformanceTrace &) = delete;
    PerformanceTrace &operator=(const PerformanceTrace &) = delete;

    static PerformanceTrace *current();
    static void count(const char *metric, qint64 amount = 1);
    static void observe(const char *metric, qint64 value);
    void duration(const char *metric, qint64 nanoseconds);
    QJsonObject result() const;

private:
    PerformanceTrace *m_previous;
    QHash<QByteArray, QVector<qint64>> m_durations;
    QHash<QByteArray, QVector<qint64>> m_observations;
    QHash<QByteArray, qint64> m_counts;
    QHash<QByteArray, qint64> m_dropped;
};

class PerformanceTimer
{
public:
    explicit PerformanceTimer(const char *metric);
    ~PerformanceTimer() { finish(); }
    void finish();

private:
    PerformanceTrace *m_trace;
    const char *m_metric;
    QElapsedTimer m_timer;
};

} // namespace pano
