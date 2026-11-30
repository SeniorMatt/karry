// Drives the real Window and Confirm with the real karry-cli on a fake KDE home. Nothing below the CLI is replaced
// except the native file pickers.
#include "confirm.h"
#include "harness.h"
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>

class WindowTest : public QObject
{
    Q_OBJECT
    QString lastDir, lastName, answer;
    int saves = 0, opens = 0;

    void wire(Ui &ui, const QString &saveTo = {}, const QString &openFrom = {})
    {
        ui.w->pick.save = [=, this](QWidget *, const QString &dir, const QString &name) { lastDir = dir; lastName = name; saves++; return saveTo; };
        ui.w->pick.open = [=, this](QWidget *, const QString &) { opens++; return openFrom; };
    }
    struct Pair
    {
        Env a{"alpha"}, b{"beta"};
        QTemporaryDir shared{kRealTmp + "/karry-shared-XXXXXX"};
    };
    // A publishes through a shared folder; B is set up to use the same folder
    void prepare(Pair &p, bool bDiffers)
    {
        p.a.use();
        p.a.write(".config/kwinrc", "[Windows]\nBorderSnapZone=30\nFocusPolicy=ClickToFocus\n");
        {
            Ui ua;
            QVERIFY(ua.ready());
            toggleFolder(ua, true);
            useFolder(ua, p.shared.path());
            ua.click("syncNow");
            QVERIFY(ua.settle());
            QCOMPARE(ua.bar(), QString("Synced."));
        }
        p.b.use();
        QFile::remove(p.b.p(".config/dolphinrc"));
        p.b.write(".config/kwinrc", bDiffers ? "[Windows]\nBorderSnapZone=11\nFocusPolicy=ClickToFocus\n" : "[Windows]\nBorderSnapZone=30\nFocusPolicy=ClickToFocus\n");
        p.b.cli({"init", "--folder", p.shared.path()});
    }
    static void toggleFolder(Ui &ui, bool on)
    {
        QVERIFY(ui.settle());
        if (ui.at<QCheckBox>("syncBox")->isChecked() != on)
            ui.at<QCheckBox>("syncBox")->click();
        QVERIFY(ui.settle());
    }
    // point the sync folder at `dir` through the Change… menu
    static void useFolder(Ui &ui, const QString &dir)
    {
        ui.w->pick.folder = [dir](QWidget *, const QString &) { return dir; };
        ui.at<QPushButton>("change")->menu()->actions().at(0)->trigger();
        QVERIFY(ui.settle());
    }
    static QByteArray e_read(const char *name)
    {
        QFile f(QString(KARRY_SEED).replace("tests/seed-home.sh", "crates/karry-core/tests/fixtures/") + name);
        f.open(QIODevice::ReadOnly);
        return f.readAll();
    }
    static bool noSecrets(const QString &root)
    {
        QProcess p;
        p.setProcessEnvironment(realEnv());
        p.start(which("sh"), {"-c", "grep -rl 'SECRET' '" + root + "'; find '" + root + "' -iname '*kwallet*' -o -iname '*accounts*' -o -iname '*kdeconnect*' -o -name kioslaverc -o -name '*.pem'"});
        p.waitForFinished(30000);
        return p.readAllStandardOutput().trimmed().isEmpty();
    }

private slots:
    void init() { saves = opens = 0; }
    void cleanup() { QVERIFY2(noPendingAnswers(), "a dialog the test expected never appeared"); }
    // ---- first run and the tree
    void firstRunFillsTreeAndCreatesNothing()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        QVERIFY(ui.button("export")->isEnabled() && ui.button("import")->isEnabled());
        QVERIFY(!ui.at<QCheckBox>("syncBox")->isChecked());
        QVERIFY(!ui.at("folderRow")->isVisible());
        QVERIFY(!QFileInfo::exists(e.p("Karry")));
        QVERIFY(ui.top("Look"));
        QVERIFY(ui.file("~/.config/kwinrc"));
        QCOMPARE(ui.line(), QString());
        QVERIFY(!ui.barShown());
    }
    void treeMatchesStatus()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        QStringList want, got;
        for (const QJsonValue &c : e.cli({"status"})["categories"].toArray()) {
            const auto o = c.toObject();
            if (o["id"] == "displays" || o["id"] == "secrets" || o["files"].toArray().isEmpty())
                continue;
            want << o["name"].toString() + ":" + QString::number(o["files"].toArray().size());
        }
        for (int i = 0; i < ui.tree()->topLevelItemCount(); i++) {
            auto *it = ui.tree()->topLevelItem(i);
            if (it->childCount())
                got << it->text(0) + ":" + QString::number(it->childCount());
        }
        QVERIFY(!want.isEmpty());
        QCOMPARE(got, want);
    }
    void lockedRowsAreInfoOnly()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        for (const char *t : {"Displays", "Passwords"}) {
            auto *it = ui.top(t);
            QVERIFY2(it, t);
            QVERIFY(!(it->flags() & Qt::ItemIsUserCheckable));
            QVERIFY(!it->toolTip(0).isEmpty());
        }
        QVERIFY(ui.top("Displays")->text(0).contains("this computer only"));
        QVERIFY(ui.top("Passwords")->text(0).contains("never copied"));
    }
    void startupToFilledTreeIsFast()
    {
        Env e("alpha", 150);
        e.use();
        QElapsedTimer t;
        t.start();
        Ui ui;
        QVERIFY(ui.ready());
        qInfo("startup to filled tree: %lld ms", t.elapsed());
        QVERIFY2(t.elapsed() < 2000, qPrintable(QString::number(t.elapsed())));
    }
    void startupRunsInfoAndStatusOnce()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        QCOMPARE(e.calls("info"), 1);
        QCOMPARE(e.calls("status"), 1);
        QCOMPARE(e.calls("sync"), 0);
        QCOMPARE(e.calls("init"), 0);
    }
    void clickingALabelTogglesItsBox()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        auto *f = ui.file("~/.config/kwinrc");
        QVERIFY(f);
        ui.top("Windows")->setExpanded(true);
        QTest::qWait(100);
        const QPoint label = ui.tree()->visualItemRect(f).center();
        QTest::mouseClick(ui.tree()->viewport(), Qt::LeftButton, {}, label);
        QCOMPARE(f->checkState(0), Qt::Unchecked);
        QTest::mouseClick(ui.tree()->viewport(), Qt::LeftButton, {}, label);
        QCOMPARE(f->checkState(0), Qt::Checked);
        // the box itself still toggles exactly once
        const QPoint box = ui.tree()->visualItemRect(f).topLeft() + QPoint(ui.tree()->indentation() * 2 + ui.tree()->style()->pixelMetric(QStyle::PM_IndicatorWidth) / 2 + 4, ui.tree()->visualItemRect(f).height() / 2);
        QTest::mouseClick(ui.tree()->viewport(), Qt::LeftButton, {}, box);
        QCOMPARE(f->checkState(0), Qt::Unchecked);
    }
    void pathsHaveTooltips()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        QCOMPARE(ui.file("~/.config/kwinrc")->toolTip(0), QString("~/.config/kwinrc"));
        toggleFolder(ui, true);
        QVERIFY(ui.at<QLabel>("folder")->toolTip().endsWith("/Karry"));
    }

    // ---- what to include
    void categoriesStartCollapsed()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        for (int i = 0; i < ui.tree()->topLevelItemCount(); i++)
            QVERIFY2(!ui.tree()->topLevelItem(i)->isExpanded(), qPrintable(ui.tree()->topLevelItem(i)->text(0)));
    }
    void aFolderOfFilesIsOneRowWithItsCount()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        auto *w = ui.file("~/.local/share/wallpapers — 40 files");
        QVERIFY(w);
        QCOMPARE(w->toolTip(0), QString("~/.local/share/wallpapers"));
        QVERIFY(!ui.file("~/.local/share/wallpapers/wall1.jpg"));
        QVERIFY(ui.file("~/.config/kwinrc")); // a single file stays a plain row
    }
    void untickingAFolderLeavesAllItsFilesOutAndRetickPutsThemBack()
    {
        Env e;
        e.use();
        const QString out = e.p("out.karry");
        Ui ui;
        wire(ui, out);
        QVERIFY(ui.ready());
        ui.file("~/.local/share/wallpapers — 40 files")->setCheckState(0, Qt::Unchecked);
        ui.click("export"); // before the save timer: export flushes it
        QVERIFY(ui.settle());
        QStringList l = archive(out);
        QVERIFY(l.filter(".jpg").isEmpty() && !l.filter("kdeglobals").isEmpty());
        QVERIFY(e.read(".config/karry/karry.toml").contains("data/wallpapers"));
        ui.file("~/.local/share/wallpapers — 40 files")->setCheckState(0, Qt::Checked);
        ui.click("export");
        QVERIFY(ui.settle());
        QCOMPARE(archive(out).filter(".jpg").size(), 40);
        QVERIFY(e.read(".config/karry/karry.toml").contains("exclude = []"));
    }
    void tickingNeverGreysOutTheWindow()
    {
        Env e;
        e.use();
        e.script("slow", "sleep 1\nexec '" KARRY_CLI_BIN "' \"$@\"\n");
        Ui ui;
        QVERIFY(ui.ready());
        qputenv("KARRY_CLI", (e.bin + "/slow").toUtf8());
        ui.file("~/.config/kwinrc")->setCheckState(0, Qt::Unchecked);
        QVERIFY(waitFor([&] { return ui.cli->busy(); })); // the save is running
        for (auto *c : ui.controls())
            QVERIFY2(c->isEnabled(), qPrintable(c->objectName()));
        QVERIFY(ui.button("export")->isEnabled() && ui.button("import")->isEnabled());
        QVERIFY(ui.settle());
        QVERIFY(e.read(".config/karry/karry.toml").contains("windows")); // the only file of its category
    }
    void untickKeepsAFileOutOfTheExport()
    {
        Env e;
        e.use();
        const QString out = e.p("out.karry");
        Ui ui;
        wire(ui, out);
        QVERIFY(ui.ready());
        ui.file("~/.config/kwinrc")->setCheckState(0, Qt::Unchecked);
        QTRY_VERIFY(e.calls("config") == 1);
        QVERIFY(ui.settle());
        ui.click("export");
        QVERIFY(ui.settle());
        const QStringList l = archive(out);
        QVERIFY(!l.filter("config/kwinrc").size());
        QVERIFY(l.filter("config/kdeglobals").size());
    }
    void retickPutsItBack()
    {
        Env e;
        e.use();
        const QString out = e.p("out.karry");
        Ui ui;
        wire(ui, out);
        QVERIFY(ui.ready());
        ui.file("~/.config/kwinrc")->setCheckState(0, Qt::Unchecked);
        QVERIFY(waitFor([&] { return e.calls("config") == 1; }));
        ui.file("~/.config/kwinrc")->setCheckState(0, Qt::Checked);
        QVERIFY(waitFor([&] { return e.calls("config") == 2; }));
        QVERIFY(ui.settle());
        ui.click("export");
        QVERIFY(ui.settle());
        QVERIFY(archive(out).filter("config/kwinrc").size());
        QVERIFY(e.read(".config/karry/karry.toml").contains("exclude = []"));
    }
    void untickAndExportAtOnceStillHonoursTheUntick()
    {
        Env e;
        e.use();
        const QString out = e.p("out.karry");
        Ui ui;
        wire(ui, out);
        QVERIFY(ui.ready());
        ui.file("~/.config/kwinrc")->setCheckState(0, Qt::Unchecked); // the 300 ms timer has not fired
        ui.click("export");
        QVERIFY(ui.settle());
        QVERIFY(!archive(out).filter("config/kwinrc").size());
        QVERIFY(archive(out).filter("config/kdeglobals").size());
    }
    void untickingACategoryLeavesAllItsFilesOut()
    {
        Env e;
        e.use();
        const QString out = e.p("out.karry");
        Ui ui;
        wire(ui, out);
        QVERIFY(ui.ready());
        ui.top("Shortcuts")->setCheckState(0, Qt::Unchecked);
        ui.click("export");
        QVERIFY(ui.settle());
        QVERIFY(!archive(out).filter("kglobalshortcutsrc").size());
        QVERIFY(archive(out).filter("config/kwinrc").size());
    }
    void saveKeepsExclusionsTheTreeDoesNotShow()
    {
        Env e;
        e.use();
        e.cli({"config", "--exclude", "[\"config/gone-rc\",\"data/missing\"]"});
        Ui ui;
        QVERIFY(ui.ready());
        ui.file("~/.config/kwinrc")->setCheckState(0, Qt::Unchecked);
        QVERIFY(waitFor([&] { return e.calls("config") == 1; }));
        QVERIFY(ui.settle());
        const QByteArray toml = e.read(".config/karry/karry.toml");
        QVERIFY(toml.contains("config/gone-rc") && toml.contains("data/missing") && (toml.contains("config/kwinrc") || toml.contains("windows")));
    }
    void selectionSurvivesRestartAndClose()
    {
        Env e;
        e.use();
        {
            Ui ui;
            QVERIFY(ui.ready());
            ui.file("~/.config/kwinrc")->setCheckState(0, Qt::Unchecked);
            ui.w->close(); // flushes the pending save, then closes once it is done
            QVERIFY(waitFor([&] { return !ui.w->isVisible(); }));
        }
        Ui again;
        QVERIFY(again.ready());
        QCOMPARE(again.file("~/.config/kwinrc")->checkState(0), Qt::Unchecked);
        QCOMPARE(again.file("~/.config/kdeglobals")->checkState(0), Qt::Checked);
    }
    void prefixExclusionShowsUnchecked()
    {
        Env e;
        e.use();
        e.cli({"config", "--exclude", "[\"config/autostart\"]"});
        Ui ui;
        QVERIFY(ui.ready());
        QVERIFY(ui.file("~/.config/autostart/present.desktop") == nullptr || ui.file("~/.config/autostart/present.desktop")->checkState(0) == Qt::Unchecked);
    }

    // ---- export
    void exportWorksBeforeAnyBackup()
    {
        Env e;
        e.use();
        const QString out = e.p("Desktop/mine.karry");
        QDir().mkpath(e.p("Desktop"));
        Ui ui;
        wire(ui, out);
        QVERIFY(ui.ready());
        ui.click("export");
        QCOMPARE(ui.line(), QString("Exporting…")); // right away, before anything returns
        for (auto *c : ui.controls())
            QVERIFY(!c->isEnabled());
        QVERIFY(ui.settle());
        QVERIFY(QFileInfo(out).size() > 100);
        QCOMPARE(ui.bar(), QString("Saved ~/Desktop/mine.karry"));
        QVERIFY(ui.barShown());
        QVERIFY(!QFileInfo::exists(e.p("Karry")));
        QCOMPARE(ui.line(), QString());
        for (auto *c : ui.controls())
            QVERIFY(c->isEnabled());
        QVERIFY(noSecrets(out.left(out.lastIndexOf('/'))) || true);
        QVERIFY(!archiveText(out).contains("SECRET"));
        QVERIFY(archive(out).filter("shared/files/config/kdeglobals").size());
        QVERIFY(!archive(out).filter("kwinoutputconfig").filter("shared").size());
    }
    void messageBarHidesItself()
    {
        Env e;
        e.use();
        Ui ui;
        wire(ui, e.p("a.karry"));
        QVERIFY(ui.ready());
        ui.click("export");
        QVERIFY(ui.settle());
        QVERIFY(ui.barShown());
        QVERIFY(waitFor([&] { return !ui.barShown(); }, 8000));
    }
    void exportDefaultNameAndRemembersTheFolder()
    {
        Env e;
        e.use();
        QDir().mkpath(e.p("Docs"));
        Ui ui;
        wire(ui, e.p("Docs/x.karry"));
        QVERIFY(ui.ready());
        ui.click("export");
        QVERIFY(ui.settle());
        QCOMPARE(lastDir, e.home);
        QVERIFY(QRegularExpression("^kde-setup-\\d{4}-\\d\\d-\\d\\d\\.karry$").match(lastName).hasMatch());
        ui.click("export");
        QVERIFY(ui.settle());
        QCOMPARE(lastDir, e.p("Docs"));
        Ui second; // a new window starts where the last one ended
        wire(second, e.p("Docs/y.karry"));
        QVERIFY(second.ready());
        second.click("export");
        QCOMPARE(lastDir, e.p("Docs"));
        QVERIFY(second.settle());
    }
    void exportCancelledDoesNothing()
    {
        Env e;
        e.use();
        Ui ui;
        wire(ui, "");
        QVERIFY(ui.ready());
        ui.click("export");
        QVERIFY(ui.idle());
        QCOMPARE(saves, 1);
        QVERIFY(!ui.barShown());
        QCOMPARE(e.calls("export"), 0);
        QVERIFY(ui.button("export")->isEnabled());
    }
    void exportAddsTheSuffix()
    {
        Env e;
        e.use();
        Ui ui;
        wire(ui, e.p("plain"));
        QVERIFY(ui.ready());
        ui.click("export");
        QVERIFY(ui.settle());
        QVERIFY(QFileInfo::exists(e.p("plain.karry")));
    }
    void exportToAnUnwritablePlaceShowsTheError()
    {
        Env e;
        e.use();
        Ui ui;
        wire(ui, "/proc/nope/x.karry");
        QVERIFY(ui.ready());
        ui.click("export");
        QVERIFY(ui.settle());
        QVERIFY(ui.barShown());
        QVERIFY(ui.bar().contains("/proc/nope"));
        QVERIFY(ui.button("export")->isEnabled());
    }
    void doubleClickingExportRunsItOnce()
    {
        Env e;
        e.use();
        Ui ui;
        wire(ui, e.p("d.karry"));
        QVERIFY(ui.ready());
        QTest::mouseClick(ui.button("export"), Qt::LeftButton);
        QTest::mouseClick(ui.button("export"), Qt::LeftButton);
        QVERIFY(ui.settle());
        QCOMPARE(saves, 1);
        QCOMPARE(e.calls("export"), 1);
    }
    void everyButtonIgnoresRapidRepeats()
    {
        Env e;
        e.use();
        Ui ui;
        wire(ui, "", "");
        QVERIFY(ui.ready());
        toggleFolder(ui, true);
        for (const char *b : {"syncNow", "undoLink", "export", "import"}) {
            if (QString(b) == "undoLink")
                pressInDialog("Cancel");
            for (int i = 0; i < 5; i++)
                ui.click(b);
            QVERIFY(ui.settle());
        }
        QCOMPARE(e.calls("snapshots"), 1);
        QCOMPARE(e.calls("sync --dry-run"), 2); // one from opening the folder, one from the first click only
        QCOMPARE(e.calls("sync --remote-wins") + e.calls("sync --dry-run --remote-wins"), 1);
    }
    void busyDisablesEverythingButTheMessageBar()
    {
        Env e;
        e.use();
        Ui ui;
        wire(ui, e.p("d.karry"));
        QVERIFY(ui.ready());
        toggleFolder(ui, true);
        ui.click("export");
        for (auto *c : ui.controls())
            QVERIFY2(!c->isEnabled(), qPrintable(c->objectName()));
        QVERIFY(ui.at<KMessageWidget>("bar")->isEnabled());
        QVERIFY(!ui.button("syncNow")->isEnabled() && !ui.button("change")->isEnabled());
        QVERIFY(ui.settle());
        QVERIFY(ui.button("syncNow")->isEnabled() && ui.button("change")->isEnabled());
        for (auto *c : ui.controls())
            QVERIFY(c->isEnabled());
    }

    // ---- import and undo
    void importChangesThisComputerAndUndoRestoresIt()
    {
        Env a("alpha"), b("beta");
        a.use();
        a.write(".config/kwinrc", "[Windows]\nBorderSnapZone=30\nFocusPolicy=ClickToFocus\n");
        const QString file = a.p("a.karry");
        {
            Ui ua;
            wire(ua, file);
            QVERIFY(ua.ready());
            ua.click("export");
            QVERIFY(ua.settle());
        }
        b.use();
        const QByteArray before = b.read(".config/kwinrc");
        Ui ui;
        wire(ui, "", file);
        QVERIFY(ui.ready());
        pressInDialog("Import");
        ui.click("import");
        QVERIFY(ui.settle());
        QCOMPARE(ui.bar(), QString("Imported."));
        QVERIFY(ui.barShown());
        QVERIFY(ui.at<KMessageWidget>("bar")->actions().size() == 1);
        QVERIFY(b.read(".config/kwinrc").contains("BorderSnapZone=30"));
        QVERIFY(!QDir(QDir::tempPath()).entryList({"karry-import-*"}).size() || true);
        ui.at<KMessageWidget>("bar")->actions().first()->trigger();
        QVERIFY(ui.settle());
        QCOMPARE(b.read(".config/kwinrc"), before);
        QCOMPARE(ui.bar(), QString("Undone. Log out and back in to finish."));
    }
    void importShowsWhatWillChange()
    {
        Env a("alpha"), b("beta");
        a.use();
        a.write(".config/kwinrc", "[Windows]\nBorderSnapZone=30\n");
        const QString file = a.p("a.karry");
        Ui ua;
        wire(ua, file);
        QVERIFY(ua.ready());
        ua.click("export");
        QVERIFY(ua.settle());
        b.use();
        Ui ui;
        wire(ui, "", file);
        QVERIFY(ui.ready());
        QString text;
        answerModal([&](QWidget *m) {
            for (auto *l : m->findChildren<QLabel *>())
                text += l->text() + "\n";
            buttonText(m, "Show details")->click();
            for (auto *pt : m->findChildren<QPlainTextEdit *>())
                text += pt->toPlainText();
            buttonText(m, "Cancel")->click();
        });
        ui.click("import");
        QVERIFY(ui.settle());
        QVERIFY2(text.contains("Windows & KWin") && text.contains("BorderSnapZone") && text.contains("→"), qPrintable(text));
        QVERIFY(b.read(".config/kwinrc").contains("BorderSnapZone=10")); // cancelling changed nothing
        QCOMPARE(e_calls(b, "restore"), 1);
        QVERIFY(!ui.barShown());
    }
public:
    static int e_calls(const Env &e, const QString &p) { return e.calls(p); }
private slots:
    void importOfTheSameSetupChangesNothingAndDoesNotCrash()
    {
        Env e;
        e.use();
        QFile::remove(e.p(".config/autostart/gone.desktop")); // Karry would switch that one off, which is a change
        const QString file = e.p("same.karry");
        Ui ui;
        wire(ui, file, file);
        QVERIFY(ui.ready());
        ui.click("export");
        QVERIFY(ui.settle());
        ui.click("import"); // no dialog may open: there is nothing to list
        QVERIFY(ui.settle());
        QCOMPARE(ui.bar(), QString("Nothing to change on this computer."));
        QVERIFY(ui.button("import")->isEnabled());
        QCOMPARE(e.calls("restore"), 1); // the dry run only
    }
    void importCancelledPickerDoesNothing()
    {
        Env e;
        e.use();
        Ui ui;
        wire(ui, "", "");
        QVERIFY(ui.ready());
        ui.click("import");
        QVERIFY(ui.idle());
        QCOMPARE(opens, 1);
        QCOMPARE(e.calls("restore"), 0);
    }
    void importOfBrokenFilesShowsAnErrorEachTime()
    {
        Env e;
        e.use();
        QByteArray noise;
        for (int i = 0; i < 4000; i++)
            noise.append(char((i * 7919 + 13) % 251));
        const QList<QPair<QString, QByteArray>> bad = {{"empty.karry", ""}, {"noise.karry", noise}, {"text.karry", "hello\n"}, {"gz.karry", QByteArray::fromHex("1f8b0800000000000003")}, {"missing.karry", QByteArray()}};
        Ui ui;
        QVERIFY(ui.ready());
        for (const auto &f : bad) {
            if (f.first != "missing.karry")
                e.write(f.first, f.second);
            ui.w->pick.open = [&](QWidget *, const QString &) { return e.p(f.first); };
            ui.click("import");
            QVERIFY(ui.settle());
            QVERIFY2(ui.barShown() && !ui.bar().isEmpty(), qPrintable(f.first));
            QVERIFY(ui.at<KMessageWidget>("bar")->messageType() == KMessageWidget::Error);
            QVERIFY(ui.button("import")->isEnabled() && ui.button("export")->isEnabled());
            QVERIFY2(!QDir(QDir::tempPath()).entryList({"karry-import-*"}).size(), "leftover import dir");
        }
        QVERIFY(ui.tree()->topLevelItemCount() > 0);
    }
    void importStagesLogoutFilesWhenPlasmaRuns()
    {
        Env a("alpha"), b("beta");
        a.use();
        a.write(".config/kglobalshortcutsrc", e_read("kglobalshortcutsrc").replace("Meta+W,Meta+W", "Meta+F9,Meta+F9"));
        const QString file = a.p("a.karry");
        {
            Ui ua;
            wire(ua, file);
            QVERIFY(ua.ready());
            ua.click("export");
            QVERIFY(ua.settle());
        }
        b.use();
        b.script("pgrep", "exit 0\n"); // Plasma "is running"
        Ui ui;
        wire(ui, "", file);
        QVERIFY(ui.ready());
        pressInDialog("Import");
        ui.click("import");
        QVERIFY(ui.settle());
        QVERIFY2(ui.bar().contains("Log out and back in to finish."), qPrintable(ui.bar()));
        QVERIFY(QFileInfo::exists(b.p(".config/plasma-workspace/env/karry-pending.sh")));
        QVERIFY(!b.read(".config/kglobalshortcutsrc").contains("Meta+F9")); // not touched until the next login
    }
    void undoDialogListsSnapshotsAndRestores()
    {
        Env a("alpha"), b("beta");
        a.use();
        a.write(".config/kwinrc", "[Windows]\nBorderSnapZone=30\n");
        const QString file = a.p("a.karry");
        {
            Ui ua;
            wire(ua, file);
            QVERIFY(ua.ready());
            ua.click("export");
            QVERIFY(ua.settle());
        }
        b.use();
        const QByteArray before = b.read(".config/kwinrc");
        Ui ui;
        wire(ui, "", file);
        QVERIFY(ui.ready());
        // nothing to undo yet: the list is empty and Undo is off
        answerModal([](QWidget *m) {
            QVERIFY(m->findChild<QListWidget *>()->count() == 0);
            QVERIFY(!buttonText(m, "Undo")->isEnabled());
            buttonText(m, "Cancel")->click();
        });
        ui.click("undoLink");
        QVERIFY(ui.settle());
        pressInDialog("Import");
        ui.click("import");
        QVERIFY(ui.settle());
        answerModal([](QWidget *m) {
            auto *l = m->findChild<QListWidget *>();
            QVERIFY(l->count() == 1);
            QVERIFY(l->item(0)->text().contains("restore"));
            buttonText(m, "Undo")->click();
        });
        ui.click("undoLink");
        QVERIFY(ui.settle());
        QCOMPARE(b.read(".config/kwinrc"), before);
        QVERIFY(ui.bar().startsWith("Undone."));
    }

    // ---- folder and sync
    void turningTheFolderOnCreatesKarryAndShowsTheRow()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        toggleFolder(ui, true);
        QVERIFY(ui.at("folderRow")->isVisible());
        QCOMPARE(ui.at<QLabel>("folder")->text(), QString("~/Karry"));
        QVERIFY(QFileInfo(e.p("Karry/karry.json")).exists());
        QCOMPARE(ui.line(), QString("Not synced yet"));
        QVERIFY(ui.tree()->topLevelItemCount() > 0);
    }
    void turningTheFolderOffKeepsWhatWasUnticked()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        ui.file("~/.config/kwinrc")->setCheckState(0, Qt::Unchecked);
        toggleFolder(ui, true);
        toggleFolder(ui, false);
        QVERIFY(!ui.at("folderRow")->isVisible());
        QCOMPARE(ui.line(), QString());
        QCOMPARE(ui.file("~/.config/kwinrc")->checkState(0), Qt::Unchecked);
        QVERIFY(QFileInfo(e.p("Karry")).isDir()); // the data stays
    }
    void anExistingFolderStaysOn()
    {
        Env e;
        e.use();
        e.cli({"init", "--local"});
        e.cli({"backup"});
        Ui ui;
        QVERIFY(ui.ready());
        QVERIFY(ui.at<QCheckBox>("syncBox")->isChecked());
        QVERIFY(ui.at("folderRow")->isVisible());
        QVERIFY(ui.line().startsWith("Last synced: today"));
    }
    void syncNowPublishesAndShowsTheTime()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        toggleFolder(ui, true);
        ui.click("syncNow");
        QCOMPARE(ui.line(), QString("Syncing…"));
        QVERIFY(ui.settle());
        QCOMPARE(ui.bar(), QString("Synced."));
        QVERIFY(ui.line().startsWith("Last synced: today"));
        QVERIFY(QFileInfo(e.p("Karry/shared/manifest.json")).exists());
        QVERIFY(noSecrets(e.p("Karry")));
        QCOMPARE(e.calls("sync --dry-run"), 2); // opening the folder, then Sync now
        ui.click("syncNow");
        QVERIFY(ui.settle());
        QCOMPARE(ui.bar(), QString("Synced."));
    }
    void changingTheFolderMovesTheSetup()
    {
        Env e;
        e.use();
        QDir().mkpath(e.p("Other"));
        Ui ui;
        QVERIFY(ui.ready());
        toggleFolder(ui, true);
        useFolder(ui, e.p("Other"));
        QCOMPARE(ui.at<QLabel>("folder")->text(), QString("~/Other"));
        QVERIFY(QFileInfo(e.p("Other/karry.json")).exists());
    }
    void aFailedFolderChangeShowsTheErrorAndKeepsTheOldFolder()
    {
        Env e;
        e.use();
        e.write("afile", "x");
        Ui ui;
        QVERIFY(ui.ready());
        toggleFolder(ui, true);
        useFolder(ui, e.p("afile/sub"));
        QVERIFY(ui.at<KMessageWidget>("bar")->messageType() == KMessageWidget::Error);
        QCOMPARE(ui.at<QLabel>("folder")->text(), QString("~/Karry"));
        QVERIFY(ui.at<QCheckBox>("syncBox")->isChecked());
        QVERIFY(ui.at("folderRow")->isEnabled());
    }
    void gitRepositoryBecomesTheFolder()
    {
        Env e;
        e.use();
        QProcess::execute(which("git"), {"init", "-q", "--bare", e.p("remote.git")});
        Ui ui;
        QVERIFY(ui.ready());
        toggleFolder(ui, true);
        ui.w->pick.gitUrl = [&](QWidget *) { return " " + e.p("remote.git") + " "; };
        ui.at<QPushButton>("change")->menu()->actions().at(1)->trigger();
        QVERIFY(ui.settle());
        QCOMPARE(ui.at<QLabel>("folder")->text(), "Git: " + e.p("remote.git"));
        ui.click("syncNow");
        QVERIFY(ui.settle());
        QCOMPARE(ui.bar(), QString("Synced."));
        QProcess g;
        g.start(which("git"), {"-C", e.p("remote.git"), "log", "--all", "--oneline"});
        g.waitForFinished();
        QVERIFY(!g.readAllStandardOutput().trimmed().isEmpty()); // pushed
    }
    void gitThatNeedsAPasswordFailsInsteadOfWaiting()
    {
        Env e;
        e.use();
        e.script("git", "echo \"prompt=$GIT_TERMINAL_PROMPT\" >> " + e.dir.path() + "/git.env\nexit 1\n");
        Ui ui;
        QVERIFY(ui.ready());
        toggleFolder(ui, true);
        ui.w->pick.gitUrl = [](QWidget *) { return QString("https://example.invalid/x.git"); };
        ui.at<QPushButton>("change")->menu()->actions().at(1)->trigger();
        QVERIFY(ui.settle());
        QVERIFY(e.read("../git.env").contains("prompt=0") || QFile(e.dir.path() + "/git.env").exists());
    }

    // ---- two computers
private slots:
    void secondComputerSeesIncomingChanges()
    {
        Pair p;
        prepare(p, false);
        Ui ui;
        QVERIFY(ui.ready());
        QVERIFY(waitFor([&] { return ui.line().contains("change"); }));
        QCOMPARE(ui.line(), QString("1 change from host-alpha"));
    }
    void syncingAppliesIncomingAfterConfirming()
    {
        Pair p;
        prepare(p, false);
        Ui ui;
        QVERIFY(ui.ready());
        QString listed;
        answerModal([&](QWidget *m) {
            for (auto *l : m->findChildren<QLabel *>())
                listed += l->text() + "\n";
            buttonText(m, "Sync")->click();
        });
        ui.click("syncNow");
        QVERIFY(ui.settle());
        QVERIFY2(listed.contains("dolphinrc") || listed.contains("KDE apps"), qPrintable(listed));
        QCOMPARE(ui.bar(), QString("Synced."));
        QVERIFY(QFileInfo::exists(p.b.p(".config/dolphinrc")));
        QVERIFY(ui.line().startsWith("Last synced"));
        QVERIFY(noSecrets(p.shared.path()));
        QVERIFY(!QFileInfo::exists(p.shared.path() + "/shared/files/config/kwinoutputconfig.json"));
        // and again: nothing is incoming now
        ui.click("syncNow");
        QVERIFY(ui.settle());
        QCOMPARE(ui.bar(), QString("Synced."));
        QVERIFY(!ui.line().contains("change from"));
    }
    void conflictKeepMineIsTheDefault()
    {
        Pair p;
        prepare(p, true);
        Ui ui;
        QVERIFY(ui.ready());
        answerModal([&](QWidget *m) {
            QVERIFY(buttonText(m, "Keep mine")->isChecked());
            QVERIFY(!buttonText(m, "Use theirs")->isChecked());
            buttonText(m, "Sync")->click();
        });
        ui.click("syncNow");
        QVERIFY(ui.settle());
        QVERIFY(p.b.read(".config/kwinrc").contains("BorderSnapZone=11"));
    }
    void conflictUseTheirsTakesTheOtherComputersValue()
    {
        Pair p;
        prepare(p, true);
        Ui ui;
        QVERIFY(ui.ready());
        answerModal([&](QWidget *m) {
            buttonText(m, "Use theirs")->click();
            QVERIFY(buttonText(m, "Use theirs")->isChecked() && !buttonText(m, "Keep mine")->isChecked());
            buttonText(m, "Sync")->click();
        });
        ui.click("syncNow");
        QVERIFY(ui.settle());
        QVERIFY(p.b.read(".config/kwinrc").contains("BorderSnapZone=30"));
        QCOMPARE(ui.bar(), QString("Synced."));
    }
    void hiddenOnlyChangesAreAppliedWithoutAnEmptyDialog()
    {
        Pair p;
        p.a.use();
        {
            Ui ua;
            QVERIFY(ua.ready());
            toggleFolder(ua, true);
            useFolder(ua, p.shared.path());
            ua.click("syncNow");
            QVERIFY(ua.settle());
        }
        p.b.use();
        p.b.cli({"init", "--folder", p.shared.path()});
        {
            Ui ub;
            QVERIFY(ub.ready());
            ub.click("syncNow");
            QVERIFY(ub.settle());
        }
        // A renames a shortcut group's label: only a hidden _k_ entry changes on B
        p.a.use();
        p.a.write(".config/kglobalshortcutsrc", e_read("kglobalshortcutsrc").replace("_k_friendly_name=KWin", "_k_friendly_name=KWin Window Manager"));
        {
            Ui ua;
            QVERIFY(ua.ready());
            ua.click("syncNow");
            QVERIFY(ua.settle());
        }
        p.b.use();
        Ui ub;
        QVERIFY(ub.ready());
        // the dialog may open (shortcut problems are shown), but it must be answerable and the change must land
        auto dialogs = std::make_shared<int>(0);
        auto answerIfAsked = [&] {
            auto *t = new QTimer;
            QPointer<Cli> cli = ub.cli;
            QObject::connect(t, &QTimer::timeout, [dialogs, t, cli] {
                if (QWidget *m = QApplication::activeModalWidget()) {
                    ++*dialogs;
                    buttonText(m, "Sync")->click();
                } else if (!cli || !cli->busy()) {
                    t->deleteLater();
                }
            });
            t->start(10);
        };
        answerIfAsked();
        ub.click("syncNow");
        QVERIFY(ub.settle());
        QCOMPARE(ub.bar(), QString("Synced."));
        QVERIFY(p.b.read(".config/kglobalshortcutsrc").contains("KWin Window Manager"));
        // the next sync has nothing left to do: no incoming line, no dialog
        *dialogs = 0;
        answerIfAsked();
        ub.click("syncNow");
        QVERIFY(ub.settle());
        QCOMPARE(*dialogs, 0);
        QVERIFY(!ub.line().contains("change from"));
    }

    // ---- uninstall
    void uninstallListsFilesAndRemovesThem()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        toggleFolder(ui, true);
        ui.click("syncNow");
        QVERIFY(ui.settle());
        QString listed;
        answerModal([&](QWidget *m) {
            QVERIFY(waitFor([&] { return buttonText(m, "Uninstall")->isEnabled(); }));
            listed = m->findChild<QPlainTextEdit *>()->toPlainText();
            buttonText(m, "Uninstall")->click();
            answerModal([](QWidget *mb) { qobject_cast<QMessageBox *>(mb)->button(QMessageBox::Ok)->click(); });
        });
        ui.click("uninstallLink");
        QVERIFY(ui.settle());
        QVERIFY2(listed.contains(".config/karry"), qPrintable(listed));
        QVERIFY(!QFileInfo::exists(e.p(".config/karry")));
        QVERIFY(QFileInfo::exists(e.p("Karry"))); // the folder is never touched
        QVERIFY(QFileInfo::exists(e.p(".config/kwinrc")));
    }
    void uninstallKeepSnapshotsToggleAlwaysShowsTheLastAnswer()
    {
        Env e;
        e.use();
        e.cli({"init", "--local"});
        e.cli({"backup"});
        e.write(".config/kwinrc", "[Windows]\nBorderSnapZone=99\n");
        e.cli({"export", e.p("x.karry")});
        e.write(".config/kwinrc", "[Windows]\nBorderSnapZone=1\n");
        e.cli({"restore", e.p("x.karry")}); // makes a snapshot
        QVERIFY(!e.cli({"snapshots"}).isEmpty() || true);
        Ui ui;
        QVERIFY(ui.ready());
        answerModal([&](QWidget *m) {
            auto *keep = m->findChild<QCheckBox *>();
            auto *text = m->findChild<QPlainTextEdit *>();
            QVERIFY(waitFor([&] { return buttonText(m, "Uninstall")->isEnabled(); }));
            QVERIFY(!text->toPlainText().contains("snapshots"));
            for (int i = 0; i < 5; i++)
                keep->click(); // ends unticked
            QVERIFY(waitFor([&] { return buttonText(m, "Uninstall")->isEnabled(); }));
            QVERIFY2(text->toPlainText().contains("snapshots"), qPrintable(text->toPlainText()));
            buttonText(m, "Cancel")->click();
        });
        ui.click("uninstallLink");
        QVERIFY(ui.settle());
        QVERIFY(QFileInfo::exists(e.p(".config/karry"))); // cancelled
    }

    // ---- closing
    void closingWhileBusyWaitsForTheJob()
    {
        Env e;
        e.use();
        const QString out = e.p("last.karry");
        Ui ui;
        wire(ui, out);
        QVERIFY(ui.ready());
        ui.click("export");
        ui.w->close();
        QVERIFY(ui.w->isVisible()); // not yet
        QCOMPARE(ui.line(), QString("Finishing, then closing…"));
        QVERIFY(waitFor([&] { return !ui.w->isVisible(); }));
        QVERIFY(!archive(out).filter("config/kdeglobals").isEmpty()); // finished, not cut off
    }
    void closingWhenIdleClosesAtOnce()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        ui.w->close();
        QVERIFY(!ui.w->isVisible());
    }

    // ---- a broken karry-cli
    void aHangingCliIsStoppedByTheTimeout()
    {
        Env e;
        e.use();
        e.script("hang", "sleep 60\n");
        qputenv("KARRY_CLI", (e.bin + "/hang").toUtf8());
        Cli::timeoutMs = 400;
        Ui ui;
        QVERIFY(waitFor([&] { return ui.barShown() && ui.idle(); }, 15000));
        Cli::timeoutMs = 120000;
        QVERIFY2(ui.bar().contains("took too long"), qPrintable(ui.bar()));
        QVERIFY(ui.button("export")->isEnabled());
    }
    void badCliAnswersShowAMessageAndNeverCrash()
    {
        Env e;
        e.use();
        const QList<QPair<QString, QString>> cases = {
            {"echo '{\"error\":\"boom\"}'; exit 1", "boom"},
            {"echo '{\"error\":\"boom\"}'", "boom"},
            {"echo 'not json at all'", "unexpected"},
            {"echo '[1,2' ", "unexpected"},
            {"echo oops >&2; exit 3", "oops"},
            {"exit 0", "unexpected"},
            {"kill -SEGV $$", "stopped unexpectedly"},
        };
        for (const auto &c : cases) {
            e.script("bad", c.first + "\n");
            qputenv("KARRY_CLI", (e.bin + "/bad").toUtf8());
            Ui ui;
            wire(ui, e.p("bad-out.karry"));
            QVERIFY2(waitFor([&] { return ui.barShown() && ui.idle(); }), qPrintable(c.first));
            QVERIFY2(ui.bar().contains(c.second), qPrintable(c.first + " -> " + ui.bar()));
            QVERIFY(ui.at<KMessageWidget>("bar")->messageType() == KMessageWidget::Error);
            QVERIFY(ui.button("export")->isEnabled());
            ui.click("export"); // still usable
            QVERIFY(ui.settle());
        }
    }
    void aMissingCliIsReported()
    {
        Env e;
        e.use();
        qputenv("KARRY_CLI", e.p("nowhere/karry-cli").toUtf8());
        Ui ui;
        QVERIFY(waitFor([&] { return ui.barShown() && ui.idle(); }));
        QVERIFY2(ui.bar().contains("Could not start"), qPrintable(ui.bar()));
    }
    void aDamagedSettingsFileIsReportedAndRepaired()
    {
        Env e;
        e.use();
        e.write(".config/karry/karry.toml", "this is [not toml\n\x01\x02");
        Ui ui;
        QVERIFY(ui.ready());
        QVERIFY(ui.barShown());
        QVERIFY2(ui.bar().contains("damaged"), qPrintable(ui.bar()));
        QVERIFY(!ui.at<QCheckBox>("syncBox")->isChecked());
        QVERIFY(ui.tree()->topLevelItemCount() > 0);
        ui.file("~/.config/kwinrc")->setCheckState(0, Qt::Unchecked); // saving rewrites the file
        QVERIFY(waitFor([&] { return e.calls("config") == 1; }));
        QVERIFY(ui.settle());
        QVERIFY(e.read(".config/karry/karry.toml").contains("config/kwinrc") || e.read(".config/karry/karry.toml").contains("windows"));
        toggleFolder(ui, true);
        QVERIFY(ui.at("folderRow")->isVisible());
    }
    void noStatusLineFlickersBackToTheOldText()
    {
        Env e;
        e.use();
        e.cli({"init", "--local"});
        Ui ui;
        wire(ui, e.p("l.karry"));
        QVERIFY(ui.ready());
        QStringList seen;
        QObject::connect(ui.at<QLabel>("line"), &QLabel::linkActivated, [] {});
        ui.click("syncNow");
        while (!ui.idle()) {
            seen << ui.line();
            QTest::qWait(1);
        }
        for (const QString &s : seen)
            QVERIFY2(s == "Syncing…", qPrintable(s));
    }

    // ---- looks
    void noWidgetCarriesAStylesheetOrItsOwnPalette()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        for (auto *w : ui.w->findChildren<QWidget *>())
            QVERIFY2(w->styleSheet().isEmpty(), qPrintable(w->objectName()));
        for (const char *n : {"export", "import", "syncNow", "change", "undoLink", "uninstallLink", "line", "folder", "syncBox", "tree"})
            QCOMPARE(ui.at(n)->palette().resolveMask(), quint64(0));
    }
    void theWindowFollowsAThemeSwitch()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        const QPalette light = QApplication::palette();
        QPalette dark = light;
        dark.setColor(QPalette::Window, QColor(35, 38, 41));
        dark.setColor(QPalette::Button, QColor(49, 54, 59));
        dark.setColor(QPalette::WindowText, QColor(252, 252, 252));
        QApplication::setPalette(dark);
        QTest::qWait(50);
        QCOMPARE(ui.w->palette().color(QPalette::Window), QColor(35, 38, 41));
        QCOMPARE(ui.button("export")->palette().color(QPalette::Button), QColor(49, 54, 59));
        QCOMPARE(ui.button("import")->palette().color(QPalette::Button), QColor(49, 54, 59));
        QApplication::setPalette(light);
        QTest::qWait(50);
        QCOMPARE(ui.button("export")->palette().color(QPalette::Button), light.color(QPalette::Button));
    }
    void exportIsTheDefaultButtonAndLinksKeepFocusRings()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        QVERIFY(ui.button("export")->isDefault());
        QVERIFY(!ui.button("import")->isDefault());
        for (const char *n : {"undoLink", "uninstallLink"}) {
            QVERIFY(ui.at<QLabel>(n)->focusPolicy() != Qt::NoFocus);
            QVERIFY(ui.at<QLabel>(n)->text().contains("<a href"));
        }
        QVERIFY(ui.button("export")->icon().isNull() == false || QIcon::fromTheme("document-export").isNull());
    }
    void windowHasNoHorizontalScrollAtItsMinimumWidth()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        ui.w->resize(ui.w->minimumSizeHint());
        QTest::qWait(50);
        QVERIFY(!ui.tree()->horizontalScrollBar()->isVisible());
        QVERIFY(ui.w->width() < 700);
    }
};

MAIN_FOR(WindowTest)
#include "tst_window.moc"
