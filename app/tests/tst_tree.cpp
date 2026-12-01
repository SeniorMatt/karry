// Ticking rows in "Choose what to include" with real mouse and key events: every click toggles exactly once,
// a double click is two clicks, and what is shown always matches what is saved.
#include "harness.h"
#include <QJsonArray>
#include <QMouseEvent>
#include <QProxyStyle>
#include <QStyleFactory>
#include <QStyleOptionViewItem>

class TreeTest : public QObject
{
    Q_OBJECT
    using Item = QTreeWidgetItem;
    enum Where { Box, Label };

    static Qt::CheckState next(Qt::CheckState s) { return s == Qt::Checked ? Qt::Unchecked : Qt::Checked; }
    static QPoint spot(QTreeWidget *t, Item *it, Where w)
    {
        t->scrollToItem(it);
        QStyleOptionViewItem o;
        o.initFrom(t);
        o.rect = t->visualItemRect(it);
        o.features = QStyleOptionViewItem::HasCheckIndicator | QStyleOptionViewItem::HasDisplay;
        o.text = it->text(0);
        o.checkState = it->checkState(0);
        return t->style()->subElementRect(w == Box ? QStyle::SE_ItemViewItemCheckIndicator : QStyle::SE_ItemViewItemText, &o, t).center();
    }
    static void click(QTreeWidget *t, Item *it, Where w) { QTest::mouseClick(t->viewport(), Qt::LeftButton, {}, spot(t, it, w)); }
    // press, release, the double-click event, release: what a mouse sends
    static void doubleClick(QTreeWidget *t, Item *it, Where w)
    {
        const QPoint p = spot(t, it, w);
        QTest::mouseClick(t->viewport(), Qt::LeftButton, {}, p);
        QMouseEvent d(QEvent::MouseButtonDblClick, p, t->viewport()->mapToGlobal(p), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(t->viewport(), &d);
        QTest::mouseRelease(t->viewport(), Qt::LeftButton, {}, p);
    }
    // a category and a theme file, each tried with the box and the label, with the category closed and open
    static void eachRow(Ui &ui, const std::function<void(Item *, Where, bool open)> &fn)
    {
        for (bool open : {false, true})
            for (Item *top : {ui.top("Windows"), ui.top("Look")}) {
                top->setExpanded(open);
                for (Item *it : {top, open ? top->child(0) : nullptr})
                    for (Where w : {Box, Label})
                        if (it)
                            fn(it, w, open);
            }
    }
    // what the tree says is switched off, as karry-cli saves it
    static QStringList shown(Ui &ui)
    {
        QStringList off;
        for (int i = 0; i < ui.tree()->topLevelItemCount(); i++) {
            Item *t = ui.tree()->topLevelItem(i);
            if (t->childCount() && t->checkState(0) == Qt::Unchecked)
                off << t->data(0, Qt::UserRole).toString();
            else
                for (int k = 0; k < t->childCount(); k++)
                    if (t->child(k)->checkState(0) == Qt::Unchecked)
                        off << t->child(k)->data(0, Qt::UserRole).toString();
        }
        off.sort();
        return off;
    }
    static QStringList saved(const Env &e)
    {
        QStringList off;
        for (const auto &x : e.cli({"status"})["exclude"].toArray())
            off << x.toString();
        off.sort();
        return off;
    }
    static bool matches(Ui &ui, const Env &e) { return waitFor([&] { return saved(e) == shown(ui); }, 5000); }

private slots:
    void oneClickTogglesOnce()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        eachRow(ui, [&](Item *it, Where w, bool open) {
            const QByteArray what = (it->text(0) + (w == Box ? " box " : " label ") + (open ? "open" : "closed")).toUtf8();
            for (int round = 0; round < 2; round++) {
                const Qt::CheckState want = next(it->checkState(0));
                const bool expanded = it->isExpanded();
                click(ui.tree(), it, w);
                QVERIFY2(it->checkState(0) == want, what.constData());
                QVERIFY2(it->isExpanded() == expanded, what.constData());
            }
        });
        QVERIFY(matches(ui, e));
    }
    void aDoubleClickIsTwoClicks()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        eachRow(ui, [&](Item *it, Where w, bool open) {
            const QByteArray what = (it->text(0) + (w == Box ? " box " : " label ") + (open ? "open" : "closed")).toUtf8();
            const Qt::CheckState want = next(next(it->checkState(0)));
            const bool expanded = it->isExpanded();
            doubleClick(ui.tree(), it, w);
            QVERIFY2(it->checkState(0) == want, what.constData());
            QVERIFY2(it->isExpanded() == expanded, what.constData()); // only the arrow expands
            doubleClick(ui.tree(), it, w); // and again: never stuck
            QVERIFY2(it->checkState(0) == next(next(want)), what.constData());
        });
        QVERIFY(matches(ui, e));
    }
    void fiveFastClicksAreFiveToggles()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        eachRow(ui, [&](Item *it, Where w, bool open) {
            const QByteArray what = (it->text(0) + (w == Box ? " box " : " label ") + (open ? "open" : "closed")).toUtf8();
            Qt::CheckState want = it->checkState(0);
            for (int i = 0; i < 5; i++) {
                want = next(want);
                click(ui.tree(), it, w);
            }
            QVERIFY2(it->checkState(0) == want, what.constData());
        });
        QVERIFY(matches(ui, e));
    }
    void spaceTogglesTheCurrentRow()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        ui.top("Windows")->setExpanded(true);
        for (Item *it : {ui.top("Windows"), ui.file("~/.config/kwinrc"), ui.top("Look")}) {
            ui.tree()->setCurrentItem(it);
            for (int i = 0; i < 2; i++) {
                const Qt::CheckState want = next(it->checkState(0));
                QTest::keyClick(ui.tree(), Qt::Key_Space);
                QCOMPARE(it->checkState(0), want);
            }
        }
        QVERIFY(matches(ui, e));
    }
    void theArrowExpandsAndDoesNotTick()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        Item *top = ui.top("Windows");
        const Qt::CheckState before = top->checkState(0);
        const QRect r = ui.tree()->visualItemRect(top);
        QTest::mouseClick(ui.tree()->viewport(), Qt::LeftButton, {}, QPoint(r.left() - 8, r.center().y()));
        QVERIFY(top->isExpanded());
        QCOMPARE(top->checkState(0), before);
    }
    // Breeze animates tree views, and an animating tree ignores the next click on an arrow
    void theArrowAnswersEveryClickEvenWithAnAnimatingStyle()
    {
        struct Animating : QProxyStyle {
            void polish(QWidget *w) override
            {
                QProxyStyle::polish(w);
                if (auto *t = qobject_cast<QTreeView *>(w))
                    t->setAnimated(true);
            }
        };
        Env e;
        e.use();
        QApplication::setStyle(new Animating);
        Ui ui;
        QVERIFY(ui.ready());
        QVERIFY(!ui.tree()->isAnimated());
        Item *top = ui.top("Windows");
        const QRect r = ui.tree()->visualItemRect(top);
        const QPoint arrow(r.left() - 8, r.center().y());
        QTest::mouseClick(ui.tree()->viewport(), Qt::LeftButton, {}, arrow);
        QTest::mouseClick(ui.tree()->viewport(), Qt::LeftButton, {}, arrow, 50);
        QVERIFY(!top->isExpanded());
        QApplication::setStyle(QStyleFactory::create("Fusion"));
    }
    void childrenFollowTheirCategory()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        Item *top = ui.top("Windows");
        top->setExpanded(true);
        click(ui.tree(), top, Label);
        QCOMPARE(top->checkState(0), Qt::Unchecked);
        for (int k = 0; k < top->childCount(); k++)
            QCOMPARE(top->child(k)->checkState(0), Qt::Unchecked);
        click(ui.tree(), top->child(0), Box);
        QCOMPARE(top->child(0)->checkState(0), Qt::Checked);
        QVERIFY(top->childCount() < 2 || top->checkState(0) == Qt::PartiallyChecked);
        QVERIFY(matches(ui, e));
    }
    void aTickMadeWhileTheTreeReloadsStays()
    {
        Env e;
        e.use();
        Ui ui;
        QVERIFY(ui.ready());
        // status answers late, like a slow disk; karry-cli init answers at once
        e.script("slow", "case \"$*\" in *status*) sleep 2;; esac\nexec '" KARRY_CLI_BIN "' \"$@\"\n");
        qputenv("KARRY_CLI", (e.bin + "/slow").toUtf8());
        ui.at<QCheckBox>("syncBox")->click(); // init, then a reload whose status is still on its way
        QVERIFY(ui.settle());
        ui.top("Windows")->setExpanded(true);
        Item *it = ui.file("~/.config/kwinrc");
        click(ui.tree(), it, Label);
        QCOMPARE(it->checkState(0), Qt::Unchecked);
        QTest::qWait(3500); // the late answer has arrived
        QVERIFY(ui.settle());
        Item *again = ui.file("~/.config/kwinrc");
        QCOMPARE(again->checkState(0), Qt::Unchecked);
        QVERIFY(matches(ui, e));
        QVERIFY(!saved(e).isEmpty());
    }
};

MAIN_FOR(TreeTest)
#include "tst_tree.moc"
