#pragma once
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QPointer>
#include <functional>

// Runs karry-cli --json, one job at a time (read-only jobs may overlap), each with a time limit.
// A quiet job (saving the ticks) does not make the window look busy.
// done() runs on success, fail() (or the failed() signal when there is none) otherwise.
class Cli : public QObject
{
    Q_OBJECT
public:
    using Done = std::function<void(const QJsonValue &)>;
    using Fail = std::function<void(const QString &)>;
    using QObject::QObject;
    void run(const QStringList &args, QObject *context, Done done, Fail fail = {}, bool readOnly = false, bool quiet = false);
    bool busy() const { return m_total > 0; }
    static QString binary(); // KARRY_CLI overrides the search
    static int timeoutMs;

signals:
    void busyChanged(bool busy);
    void failed(const QString &message);

private:
    struct Job {
        QStringList args;
        QPointer<QObject> context;
        Done done;
        Fail fail;
        bool readOnly, quiet;
    };
    void pump();
    void start(const Job &job);
    void finish(const Job &job, const QJsonValue &value, const QString &error);

    QList<Job> m_queue;
    int m_running = 0, m_runningReadOnly = 0, m_total = 0, m_loud = 0;
};
