// Saves a picture of every window and dialog state, light and dark, into $KARRY_SHOTS. Skipped when it is not set.
#include "confirm.h"
#include "harness.h"
#include <QListWidget>
#include <QMenu>
#include <QStyleFactory>
#include <QStyleHints>

static QPalette breeze(bool dark)
{
    auto c = [](int r, int g, int b) { return QColor(r, g, b); };
    QGuiApplication::styleHints()->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
    QPalette p = QApplication::style()->standardPalette(); // every role set, then Breeze's colours on top
    const QColor win = dark ? c(35, 38, 41) : c(239, 240, 241), base = dark ? c(27, 30, 32) : c(252, 252, 252), text = dark ? c(252, 252, 252) : c(35, 38, 41),
                 btn = dark ? c(49, 54, 59) : c(239, 240, 241), hi = c(61, 174, 233);
    p.setColor(QPalette::Window, win);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, dark ? c(35, 38, 41) : c(247, 247, 247));
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, btn);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::Highlight, hi);
    p.setColor(QPalette::HighlightedText, c(252, 252, 252));
    p.setColor(QPalette::PlaceholderText, dark ? c(160, 163, 166) : c(112, 115, 118));
    p.setColor(QPalette::ToolTipBase, dark ? c(49, 54, 59) : c(247, 247, 247));
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::Link, c(41, 128, 185));
    p.setColor(QPalette::Disabled, QPalette::WindowText, dark ? c(127, 140, 141) : c(160, 163, 166));
    p.setColor(QPalette::Disabled, QPalette::ButtonText, dark ? c(127, 140, 141) : c(160, 163, 166));
    p.setColor(QPalette::Disabled, QPalette::Text, dark ? c(127, 140, 141) : c(160, 163, 166));
    return p;
}

class ShotsTest : public QObject
{
    Q_OBJECT
    QString dir, mode;
    bool real = qEnvironmentVariableIsSet("KARRY_SHOT_REAL");
    void shot(QWidget *w, const QString &state)
    {
        QTest::qWait(500); // let animations finish
        QVERIFY(w->grab().save(dir + "/" + state + "-" + mode + ".png"));
    }
    void shotModal(const QString &state)
    {
        answerModal([=, this](QWidget *m) {
            QTest::qWait(300);
            shot(m, state);
            m->close();
        });
    }
    void run(bool dark)
    {
        mode = dark ? "dark" : "light";
        if (!real) { // under a real Plasma session the platform theme already gives Breeze
            QApplication::setPalette(breeze(dark));
            QIcon::setThemeName(dark ? "breeze-dark" : "breeze");
        }
        Env a("alpha", 6), b("beta", 6);
        a.use();
        a.write(".config/kwinrc", "[Windows]\nBorderSnapZone=30\nFocusPolicy=ClickToFocus\n");
        const QString file = a.p("a.karry");
        QTemporaryDir shared{kRealTmp + "/karry-shared-XXXXXX"};
        {
            Ui ui;
            ui.w->pick.save = [&](QWidget *, const QString &, const QString &) { return file; };
            QVERIFY(ui.ready());
            shot(ui.w.get(), "main-collapsed");
            ui.top("Windows")->setExpanded(true);
            ui.top("Look")->setExpanded(true);
            ui.file("~/.config/kwinrc")->setCheckState(0, Qt::Unchecked);
            ui.file("~/.config/kwinrc")->setCheckState(0, Qt::Checked);
            ui.file("~/.local/share/wallpapers — 40 files")->setCheckState(0, Qt::Unchecked);
            QTest::qWait(100);
            shot(ui.w.get(), "main-first-run");
            ui.click("export");
            QVERIFY(ui.settle());
            shot(ui.w.get(), "main-saved");
            ui.at<QCheckBox>("syncBox")->click();
            QVERIFY(ui.settle());
            ui.w->pick.folder = [&](QWidget *, const QString &) { return shared.path(); };
            ui.at<QPushButton>("change")->menu()->actions().at(0)->trigger();
            QVERIFY(ui.settle());
            shot(ui.w.get(), "main-folder-on");
            ui.click("syncNow");
            QVERIFY(ui.settle());
            shot(ui.w.get(), "main-synced");
            ui.at<QPushButton>("change")->menu()->popup(ui.at<QPushButton>("change")->mapToGlobal(QPoint(0, 30)));
            QTest::qWait(300);
            shot(ui.at<QPushButton>("change")->menu(), "menu-change");
            ui.at<QPushButton>("change")->menu()->close();
            shotModal("dialog-uninstall");
            ui.click("uninstallLink");
            QVERIFY(ui.settle());
            shotModal("dialog-undo-empty");
            ui.click("undoLink");
            QVERIFY(ui.settle());
        }
        b.use();
        QFile::remove(b.p(".config/dolphinrc"));
        b.write(".config/kwinrc", "[Windows]\nBorderSnapZone=11\nFocusPolicy=ClickToFocus\n");
        b.cli({"init", "--folder", shared.path()});
        {
            Ui ui;
            ui.w->pick.open = [&](QWidget *, const QString &) { return file; };
            QVERIFY(ui.ready());
            QVERIFY(waitFor([&] { return ui.line().contains("change"); }));
            qInfo() << "enabled" << ui.button("syncNow")->isEnabled() << ui.button("import")->isEnabled() << ui.button("export")->isEnabled();
            shot(ui.w.get(), "main-incoming");
            shotModal("dialog-sync-conflict");
            ui.click("syncNow");
            QVERIFY(ui.settle());
            shotModal("dialog-import");
            ui.click("import");
            QVERIFY(ui.settle());
            // a real import, to get something to undo and a bar with the Undo button
            pressInDialog("Import");
            ui.click("import");
            QVERIFY(ui.settle());
            shot(ui.w.get(), "main-imported-undo");
            shotModal("dialog-undo");
            ui.click("undoLink");
            QVERIFY(ui.settle());
        }
        {
            e_bad(a);
            Ui ui;
            QVERIFY(waitFor([&] { return ui.barShown() && ui.idle(); }));
            shot(ui.w.get(), "main-error");
        }
        a.use();
        a.script("slow", "sleep 3\nexec '" KARRY_CLI_BIN "' \"$@\"\n");
        {
            Ui ui;
            ui.w->pick.save = [&](QWidget *, const QString &, const QString &) { return file; };
            QVERIFY(ui.ready());
            qputenv("KARRY_CLI", (a.bin + "/slow").toUtf8());
            ui.click("export");
            QTest::qWait(200);
            shot(ui.w.get(), "main-busy");
            QVERIFY(ui.settle());
        }
        {
            Ui ui(false);
            ui.w->show();
            QTest::qWaitForWindowExposed(ui.w.get());
            QVERIFY(ui.ready());
            QTest::qWait(300);
            ui.w->resize(ui.w->minimumSizeHint());
            QTest::qWait(300);
            shot(ui.w.get(), "main-smallest");
        }
    }
    void e_bad(Env &e)
    {
        e.script("bad", "echo '{\"error\":\"Something went wrong while reading your settings.\"}'\nexit 1\n");
        qputenv("KARRY_CLI", (e.bin + "/bad").toUtf8());
    }

private slots:
    void initTestCase()
    {
        dir = qEnvironmentVariable("KARRY_SHOTS");
        if (dir.isEmpty())
            QSKIP("KARRY_SHOTS is not set");
        QDir().mkpath(dir);
        const QString style = qEnvironmentVariable("KARRY_SHOT_STYLE", "breeze");
        if (!real && QStyleFactory::keys().contains(style, Qt::CaseInsensitive))
            QApplication::setStyle(style);
    }
    void light() { run(false); }
    void dark() { run(true); }
};

MAIN_FOR(ShotsTest)
#include "tst_shots.moc"
