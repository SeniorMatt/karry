// Shared by the GUI tests: a fake machine on disk, a logging wrapper around the real karry-cli, and small helpers.
#pragma once
#include "cli.h"
#include "window.h"
#include <KLocalizedString>
#include <KMessageWidget>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <functional>

// the PATH the test program started with: tools are looked up here, never in a fake computer's PATH
inline const QStringList kRealPath = QString::fromLocal8Bit(qgetenv("PATH")).split(':');
inline const QString kRealTmp = QDir::tempPath();
inline QProcessEnvironment realEnv()
{
    auto e = QProcessEnvironment::systemEnvironment();
    e.insert("PATH", kRealPath.join(':'));
    return e;
}
inline QString which(const QString &tool) { return QStandardPaths::findExecutable(tool, kRealPath); }

// One fake computer: HOME, a fake /etc and /usr, a PATH with only what karry needs, and a log of every karry-cli call.
struct Env
{
    QTemporaryDir dir{kRealTmp + "/karry-test-XXXXXX"};
    QString home, sys, bin, log;
    explicit Env(const QString &name = "alpha", int plugins = 4)
    {
        const QString base = dir.path();
        home = base + "/home";
        sys = base + "/sys";
        bin = base + "/bin";
        log = base + "/calls.log";
        QDir().mkpath(bin);
        QProcess seed;
        seed.setProcessEnvironment([&] {
            auto e = QProcessEnvironment::systemEnvironment();
            e.insert("PATH", kRealPath.join(':'));
            e.insert("SEED_PLUGINS", QString::number(plugins));
            return e;
        }());
        seed.start(which("bash"), {KARRY_SEED, base, name});
        if (!seed.waitForFinished(120000) || seed.exitCode() != 0)
            qFatal("seeding the fake machine failed: %s", qPrintable(seed.readAllStandardError()));
        for (const char *tool : {"git", "sh", "tar", "ssh", "cat", "rm", "mkdir", "cp", "sleep", "gzip", "grep", "sed", "dirname", "basename"}) {
            const QString p = which(tool);
            if (!p.isEmpty())
                QFile::link(p, bin + "/" + tool);
        }
        script("karry-cli", QString("echo \"$@\" >> '%1'\nexec '%2' \"$@\"\n").arg(log, KARRY_CLI_BIN));
    }
    QString script(const QString &name, const QString &body)
    {
        QFile::remove(bin + "/" + name); // never write through a link to a real tool
        QFile f(bin + "/" + name);
        if (!f.open(QIODevice::WriteOnly))
            qFatal("cannot write %s", qPrintable(f.fileName()));
        f.write(("#!/bin/sh\n" + body).toUtf8());
        f.setPermissions(QFile::permissions(f.fileName()) | QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther);
        return f.fileName();
    }
    // Make this the computer every new karry-cli and Window belongs to.
    void use()
    {
        qputenv("HOME", home.toUtf8());
        qputenv("KARRY_SYSROOT", sys.toUtf8());
        qputenv("KARRY_CLI", (bin + "/karry-cli").toUtf8());
        qputenv("PATH", (bin + ":" + sys + "/usr/bin").toUtf8());
        for (const char *v : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "APPIMAGE", "KDE_SESSION_VERSION"})
            qunsetenv(v);
        QDir().mkpath(dir.path() + "/tmp");
        qputenv("TMPDIR", (dir.path() + "/tmp").toUtf8()); // leftovers of karry-cli show up here
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, home + "/.config");
    }
    QString p(const QString &rel) const { return home + "/" + rel; }
    QByteArray read(const QString &rel) const
    {
        QFile f(p(rel));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    void write(const QString &rel, const QByteArray &data) const
    {
        QDir().mkpath(QFileInfo(p(rel)).absolutePath());
        QFile f(p(rel));
        f.open(QIODevice::WriteOnly | QIODevice::Truncate);
        f.write(data);
    }
    QStringList calls() const
    {
        QFile f(log);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList();
    }
    int calls(const QString &prefix) const
    {
        int n = 0;
        for (const QString &c : calls())
            n += c.startsWith("--json " + prefix);
        return n;
    }
    // karry-cli run to completion in this computer; returns the JSON
    QJsonObject cli(const QStringList &args) const
    {
        QProcess pr;
        pr.start(KARRY_CLI_BIN, QStringList{"--json"} + args);
        pr.waitForFinished(60000);
        return QJsonDocument::fromJson(pr.readAllStandardOutput()).object();
    }
};

inline bool waitFor(const std::function<bool()> &ok, int ms = 20000)
{
    QElapsedTimer t;
    t.start();
    while (!ok() && t.elapsed() < ms)
        QTest::qWait(10);
    return ok();
}

// A window plus the handles every test needs
struct Ui
{
    std::unique_ptr<Window> w = std::make_unique<Window>();
    Cli *cli = w->findChild<Cli *>();
    Ui(bool show = true)
    {
        if (show) {
            w->show();
            QTest::qWaitForWindowExposed(w.get());
        }
    }
    template<class T = QWidget> T *at(const char *name) const { return w->findChild<T *>(name); }
    QPushButton *button(const char *name) const { return at<QPushButton>(name); }
    QTreeWidget *tree() const { return at<QTreeWidget>("tree"); }
    QString line() const { return at<QLabel>("line")->text(); }
    QString bar() const { return at<KMessageWidget>("bar")->text(); }
    bool barShown() const { return at<KMessageWidget>("bar")->isVisible(); }
    bool idle() const { return !cli->busy(); }
    // started and finished: the tree is filled and nothing runs
    bool ready() const { return waitFor([&] { return idle() && tree()->topLevelItemCount() > 0; }); }
    bool settle() const { return waitFor([&] { return idle(); }); }
    void click(const char *name) const
    {
        if (auto *l = at<QLabel>(name)) { // a text link
            if (l->isEnabled())
                emit l->linkActivated("#");
        } else
            QTest::mouseClick(button(name), Qt::LeftButton);
    }
    QTreeWidgetItem *top(const QString &startsWith) const
    {
        for (int i = 0; i < tree()->topLevelItemCount(); i++)
            if (tree()->topLevelItem(i)->text(0).startsWith(startsWith))
                return tree()->topLevelItem(i);
        return nullptr;
    }
    QTreeWidgetItem *file(const QString &label) const
    {
        for (int i = 0; i < tree()->topLevelItemCount(); i++)
            for (int k = 0; k < tree()->topLevelItem(i)->childCount(); k++)
                if (tree()->topLevelItem(i)->child(k)->text(0) == label)
                    return tree()->topLevelItem(i)->child(k);
        return nullptr;
    }
    // every control the busy state is meant to switch off
    QList<QWidget *> controls() const { return {tree(), at("syncBox"), at("folderRow"), at("undoLink"), at("uninstallLink"), at("import"), at("export")}; }
};

// Answer the next modal dialog (file question, confirmation, message box) from outside its event loop.
inline QList<QPointer<QTimer>> &pendingAnswers()
{
    static QList<QPointer<QTimer>> l;
    return l;
}
// true when every answerModal of the test found its dialog
inline bool noPendingAnswers()
{
    bool none = true;
    for (auto &t : pendingAnswers())
        if (t) {
            none = false;
            delete t;
        }
    pendingAnswers().clear();
    return none;
}
inline void answerModal(std::function<void(QWidget *)> fn)
{
    auto *t = new QTimer;
    pendingAnswers() << t;
    auto left = std::make_shared<int>(1500);
    QObject::connect(t, &QTimer::timeout, [t, fn, left] {
        if (QWidget *m = QApplication::activeModalWidget()) {
            t->deleteLater();
            fn(m);
        } else if (--*left == 0) {
            t->deleteLater();
            QTest::qFail("no dialog appeared", __FILE__, __LINE__);
        }
    });
    t->start(10);
}
inline QPushButton *buttonText(QWidget *w, const QString &text)
{
    for (auto *b : w->findChildren<QPushButton *>())
        if (b->text().remove('&') == text)
            return b;
    return nullptr;
}
inline void pressInDialog(const QString &text)
{
    answerModal([text](QWidget *m) {
        QPushButton *b = buttonText(m, text);
        if (!b) {
            QTest::qFail(qPrintable("no button " + text), __FILE__, __LINE__);
            m->close();
            return;
        }
        b->click();
    });
}
inline QStringList archive(const QString &file)
{
    QProcess p;
    p.setProcessEnvironment(realEnv());
    p.start(which("tar"), {"tzf", file});
    p.waitForFinished(30000);
    if (p.exitCode() != 0)
        qWarning("tar %s failed: %s %s", qPrintable(file), qPrintable(which("tar")), qPrintable(p.readAllStandardError()));
    return QString::fromUtf8(p.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
}
inline QByteArray archiveText(const QString &file)
{
    QProcess p;
    p.setProcessEnvironment(realEnv());
    p.start(which("sh"), {"-c", "tar xzOf '" + file + "'"});
    p.waitForFinished(30000);
    return p.readAllStandardOutput();
}
#define MAIN_FOR(Class) \
    int main(int argc, char **argv) \
    { \
        if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) \
            qputenv("QT_QPA_PLATFORM", "offscreen"); \
        QApplication app(argc, argv); \
        KLocalizedString::setApplicationDomain("karry"); \
        QCoreApplication::setOrganizationName("KarryTest"); \
        QCoreApplication::setApplicationName("karry-test"); \
        Class t; \
        return QTest::qExec(&t, argc, argv); \
    }
