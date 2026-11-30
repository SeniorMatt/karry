// The confirmation dialog and the Cli runner on their own.
#include "confirm.h"
#include "harness.h"
#include <QClipboard>
#include <QJsonArray>
#include <QPlainTextEdit>
#include <QSignalSpy>

static QJsonObject change(const QString &type, const QString &cat, const QString &sp, const QString &group = {}, const QString &key = {}, const QString &value = {})
{
    return QJsonObject{{"type", type}, {"category", cat}, {"store_path", sp}, {"group", group}, {"key", key}, {"value", value}, {"old", "a"}, {"existing", true}, {"command", "sudo pacman -S foo"}};
}
static QJsonObject report(const QJsonArray &changes, const QJsonArray &conflicts = {}, bool logout = false, const QJsonArray &issues = {})
{
    return QJsonObject{{"plan", QJsonObject{{"changes", changes}, {"needs_logout", logout}, {"shortcut_issues", issues}, {"warnings", QJsonArray()}}}, {"conflicts", conflicts}};
}
static const QJsonObject cats{{"windows", QJsonObject{{"name", "Windows & KWin"}, {"icon", "preferences-system-windows"}}}, {"look", QJsonObject{{"name", "Look & feel"}, {"icon", "preferences-desktop-theme"}}}};

class ConfirmTest : public QObject
{
    Q_OBJECT
private slots:
    void neededMatchesWhatTheDialogShows()
    {
        QVERIFY(!Confirm::needed(report({})));
        QVERIFY(!Confirm::needed(report({change("SetKey", "shortcuts", "config/kglobalshortcutsrc", "[kwin]", "_k_friendly_name", "KWin")})));
        QVERIFY(!Confirm::needed(report({change("NeedsLogout", "shortcuts", "config/kglobalshortcutsrc")})));
        QVERIFY(Confirm::needed(report({change("SetKey", "windows", "config/kwinrc", "[Windows]", "A", "1")})));
        QVERIFY(Confirm::needed(report({change("WriteFile", "look", "config/gtk-3.0/settings.ini")})));
        QVERIFY(Confirm::needed(report({change("InstallHint", "plugins", "")})));
        QVERIFY(Confirm::needed(report({}, {QJsonObject{{"store_path", "config/kwinrc"}}})));
        QVERIFY(Confirm::needed(report({}, {}, true)));
        QVERIFY(Confirm::needed(report({}, {}, false, {QJsonObject{{"kind", "Duplicate"}, {"message", "x"}}})));
    }
    void dialogHasOneLinePerCategoryAndDetailsFolded()
    {
        const auto r = report({change("SetKey", "windows", "config/kwinrc", "[Windows]", "A", "1"), change("SetKey", "windows", "config/kwinrc", "[Windows]", "B", "2"), change("WriteFile", "look", "config/gtk-3.0/settings.ini")});
        Confirm d(r, cats, "Import", "Import", nullptr);
        d.show();
        QString all;
        for (auto *l : d.findChildren<QLabel *>())
            all += l->text() + "\n";
        QVERIFY2(all.contains("Windows & KWin — 2 settings") && all.contains("Look & feel — 1 to copy"), qPrintable(all));
        auto *more = d.findChild<QPlainTextEdit *>();
        QVERIFY(!more->isVisible());
        buttonText(&d, "Show details")->click();
        QVERIFY(more->isVisible() && more->isReadOnly());
        QVERIFY(more->toPlainText().contains("kwinrc › A"));
        QVERIFY(buttonText(&d, "Hide details"));
        QVERIFY(buttonText(&d, "Import")->isDefault());
        QVERIFY(buttonText(&d, "Cancel"));
        QVERIFY(!buttonText(&d, "Close"));
    }
    void hugeListsStayResponsive()
    {
        QJsonArray ch;
        for (int i = 0; i < 20000; i++)
            ch << change("SetKey", "windows", "config/kwinrc", "[G]", "key" + QString::number(i), "v");
        QElapsedTimer t;
        t.start();
        Confirm d(report(ch), cats, "Import", "Import", nullptr);
        d.show();
        buttonText(&d, "Show details")->click();
        qInfo("20000 changes: %lld ms", t.elapsed());
        QVERIFY(t.elapsed() < 3000);
        QVERIFY(d.findChild<QPlainTextEdit *>()->document()->blockCount() > 20000);
    }
    void conflictsOffferKeepMineAndUseTheirs()
    {
        const QJsonArray conflicts = {QJsonObject{{"store_path", "config/kwinrc"}, {"group", "[Windows]"}, {"key", "A"}, {"local", "1"}, {"remote", "2"}},
                                      QJsonObject{{"store_path", "config/other"}, {"group", ""}, {"key", ""}, {"local", "h1"}, {"remote", "h2"}}};
        Confirm d(report({}, conflicts), cats, "Sync", "Sync", nullptr);
        d.show();
        QCOMPARE(d.remoteWins().size(), 0);
        int n = 0;
        for (auto *b : d.findChildren<QPushButton *>())
            if (b->text() == "Use theirs") {
                if (n++ == 0)
                    b->click();
            }
        QCOMPARE(n, 2);
        QCOMPARE(d.remoteWins().size(), 1);
        QCOMPARE(d.remoteWins()[0].toString(), QString("config/kwinrc|[Windows]|A"));
    }
    void installHintsCanBeCopied()
    {
        Confirm d(report({change("InstallHint", "plugins", "")}), cats, "Import", "Import", nullptr);
        d.show();
        buttonText(&d, "Copy")->click();
        QCOMPARE(QApplication::clipboard()->text(), QString("sudo pacman -S foo"));
    }
    void iconsAreSharpOnHiDpi()
    {
        Confirm d(report({change("SetKey", "windows", "config/kwinrc", "[Windows]", "A", "1")}), cats, "Import", "Import", nullptr);
        d.show();
        for (auto *l : d.findChildren<QLabel *>())
            if (l->size() == QSize(16, 16) && !l->pixmap().isNull())
                QVERIFY(l->pixmap().devicePixelRatio() == l->devicePixelRatioF());
    }
    void noStylesheetsAndTheDialogFitsTheScreen()
    {
        QJsonArray ch;
        for (int i = 0; i < 40; i++)
            ch << change("SetKey", i % 2 ? "windows" : "look", "config/f" + QString::number(i), "[G]", "k", "v");
        Confirm d(report(ch), cats, "Import", "Import", nullptr);
        d.show();
        for (auto *w : d.findChildren<QWidget *>())
            QVERIFY(w->styleSheet().isEmpty());
        QVERIFY(d.height() <= QGuiApplication::primaryScreen()->availableGeometry().height());
    }
};

// ---- the runner
class CliTest : public QObject
{
    Q_OBJECT
    QStringList order;

private slots:
    void init() { Cli::timeoutMs = 120000; }
    void jobsRunOneAtATimeInOrder()
    {
        Env e;
        e.use();
        e.script("slow", "echo \"start $2\" >> " + e.dir.path() + "/order\nsleep 0.1\necho \"end $2\" >> " + e.dir.path() + "/order\necho '{}'\n");
        qputenv("KARRY_CLI", (e.bin + "/slow").toUtf8());
        QObject ctx;
        Cli cli;
        QSignalSpy busy(&cli, &Cli::busyChanged);
        int done = 0;
        for (int i = 1; i <= 3; i++)
            cli.run({QString::number(i)}, &ctx, [&](const QJsonValue &) { done++; });
        QVERIFY(waitFor([&] { return !cli.busy(); }));
        QCOMPARE(done, 3);
        QCOMPARE(busy.size(), 2); // on once, off once: no flicker between jobs
        QFile f(e.dir.path() + "/order");
        f.open(QIODevice::ReadOnly);
        QCOMPARE(QString(f.readAll()), QString("start 1\nend 1\nstart 2\nend 2\nstart 3\nend 3\n"));
    }
    void readOnlyJobsMayOverlap()
    {
        Env e;
        e.use();
        e.script("slow", "sleep 0.4\necho '{}'\n");
        qputenv("KARRY_CLI", (e.bin + "/slow").toUtf8());
        QObject ctx;
        Cli cli;
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < 3; i++)
            cli.run({"x"}, &ctx, [](const QJsonValue &) {}, {}, true);
        QVERIFY(waitFor([&] { return !cli.busy(); }));
        QVERIFY2(t.elapsed() < 1000, qPrintable(QString::number(t.elapsed())));
    }
    void aDestroyedContextGetsNoCallbacks()
    {
        Env e;
        e.use();
        e.script("ok", "echo '{}'\n");
        qputenv("KARRY_CLI", (e.bin + "/ok").toUtf8());
        Cli cli;
        int called = 0;
        {
            QObject ctx;
            cli.run({"a"}, &ctx, [&](const QJsonValue &) { called++; }, [&](const QString &) { called++; });
        }
        QVERIFY(waitFor([&] { return !cli.busy(); }));
        QCOMPARE(called, 0);
    }
    void failureGoesToTheCallbackOrTheSignal()
    {
        Env e;
        e.use();
        e.script("bad", "echo '{\"error\":\"nope\"}'\nexit 1\n");
        qputenv("KARRY_CLI", (e.bin + "/bad").toUtf8());
        QObject ctx;
        Cli cli;
        QSignalSpy failed(&cli, &Cli::failed);
        QString viaCallback;
        cli.run({"a"}, &ctx, [](const QJsonValue &) { QFAIL("done must not run"); });
        cli.run({"b"}, &ctx, [](const QJsonValue &) { QFAIL("done must not run"); }, [&](const QString &m) { viaCallback = m; });
        QVERIFY(waitFor([&] { return !cli.busy(); }));
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed[0][0].toString(), QString("nope"));
        QCOMPARE(viaCallback, QString("nope"));
    }
    void aJobStartedFromACallbackKeepsBusyOn()
    {
        Env e;
        e.use();
        e.script("ok", "echo '[]'\n");
        qputenv("KARRY_CLI", (e.bin + "/ok").toUtf8());
        QObject ctx;
        Cli cli;
        QSignalSpy busy(&cli, &Cli::busyChanged);
        cli.run({"a"}, &ctx, [&](const QJsonValue &v) {
            QVERIFY(v.isArray());
            cli.run({"b"}, &ctx, [](const QJsonValue &) {});
        });
        QVERIFY(waitFor([&] { return !cli.busy(); }));
        QCOMPARE(busy.size(), 2);
    }
    void gitNeverAsksForAPassword()
    {
        Env e;
        e.use();
        e.script("env", "printf '{\"p\":\"%s\"}' \"$GIT_TERMINAL_PROMPT\"\n");
        qputenv("KARRY_CLI", (e.bin + "/env").toUtf8());
        QObject ctx;
        Cli cli;
        QString p;
        cli.run({"a"}, &ctx, [&](const QJsonValue &v) { p = v["p"].toString(); });
        QVERIFY(waitFor([&] { return !cli.busy(); }));
        QCOMPARE(p, QString("0"));
    }
};

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    KLocalizedString::setApplicationDomain("karry");
    QCoreApplication::setOrganizationName("KarryTest");
    QCoreApplication::setApplicationName("karry-test");
    int rc = 0;
    { ConfirmTest t; rc |= QTest::qExec(&t, argc, argv); }
    { CliTest t; rc |= QTest::qExec(&t, argc, argv); }
    return rc;
}
#include "tst_confirm.moc"
