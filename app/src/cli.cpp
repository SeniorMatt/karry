#include "cli.h"
#include <KLocalizedString>
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTimer>

int Cli::timeoutMs = 120000;

QString Cli::binary()
{
    const QString forced = qEnvironmentVariable("KARRY_CLI");
    if (!forced.isEmpty())
        return forced;
    const QString beside = QCoreApplication::applicationDirPath() + "/karry-cli";
    return QFile::exists(beside) ? beside : QStandardPaths::findExecutable("karry-cli");
}

void Cli::run(const QStringList &args, QObject *context, Done done, Fail fail, bool readOnly)
{
    m_queue.append({args, context, std::move(done), std::move(fail), readOnly});
    if (!m_active) {
        m_active = true;
        emit busyChanged(true);
    }
    pump();
}

void Cli::pump()
{
    while (!m_queue.isEmpty()) {
        const bool ok = m_running == 0 || (m_queue.first().readOnly && m_runningReadOnly == m_running);
        if (!ok)
            return;
        start(m_queue.takeFirst());
    }
}

void Cli::start(const Job &job)
{
    m_running++;
    m_runningReadOnly += job.readOnly;
    const QString bin = binary();
    if (bin.isEmpty()) {
        QTimer::singleShot(0, this, [=, this] { finish(job, {}, i18n("karry-cli was not found. Reinstall Karry.")); });
        return;
    }
    auto *p = new QProcess(this);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("GIT_TERMINAL_PROMPT", "0"); // never wait for a password
    p->setProcessEnvironment(env);
    auto settled = std::make_shared<bool>(false);
    auto settle = [=, this](const QJsonValue &value, const QString &error) {
        if (std::exchange(*settled, true))
            return;
        p->deleteLater();
        finish(job, value, error);
    };
    connect(p, &QProcess::finished, this, [=](int code, QProcess::ExitStatus status) {
        if (status == QProcess::CrashExit)
            return settle({}, p->property("timedOut").toBool() ? i18n("karry-cli took too long and was stopped.") : i18n("karry-cli stopped unexpectedly."));
        const QJsonDocument doc = QJsonDocument::fromJson(p->readAllStandardOutput());
        const QString err = doc.isObject() ? doc.object().value("error").toString() : QString();
        const QString stderrText = QString::fromUtf8(p->readAllStandardError()).trimmed();
        if (err.isEmpty() && !doc.isNull() && code == 0)
            return settle(doc.isArray() ? QJsonValue(doc.array()) : QJsonValue(doc.object()), {});
        settle({}, !err.isEmpty() ? err : !stderrText.isEmpty() ? stderrText : i18n("karry-cli returned something unexpected."));
    });
    connect(p, &QProcess::errorOccurred, this, [=](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            settle({}, i18n("Could not start karry-cli."));
    });
    QTimer::singleShot(timeoutMs, p, [p] {
        if (p->state() != QProcess::NotRunning) {
            p->setProperty("timedOut", true);
            p->kill();
        }
    });
    p->start(bin, QStringList{"--json"} + job.args);
}

void Cli::finish(const Job &job, const QJsonValue &value, const QString &error)
{
    m_running--;
    m_runningReadOnly -= job.readOnly;
    if (job.context) {
        if (!error.isEmpty()) {
            if (job.fail)
                job.fail(error);
            else
                emit failed(error);
        } else if (job.done) {
            job.done(value);
        }
    }
    pump();
    if (m_running == 0 && m_queue.isEmpty()) {
        m_active = false;
        emit busyChanged(false);
    }
}
