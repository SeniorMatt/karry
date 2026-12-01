#include "window.h"
#include "confirm.h"
#include <KLocalizedString>
#include <KMessageWidget>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QStyle>
#include <QTreeWidget>
#include <QVBoxLayout>

enum { IdRole = Qt::UserRole };

static QString tilde(QString p)
{
    return p.startsWith(QDir::homePath()) ? "~" + p.mid(QDir::homePath().size()) : p;
}

static QString json(const QJsonArray &a)
{
    return QString::fromUtf8(QJsonDocument(a).toJson(QJsonDocument::Compact));
}

// What the user turned off covers a path itself or anything below it.
static bool covers(const QStringList &off, const QString &id, const QString &path)
{
    for (const QString &x : off)
        if (x == id || x == path || path.startsWith(x + '/'))
            return true;
    return false;
}

// A text link in the palette's link colour; Tab reaches it and it shows a focus ring like any link
// an underlined link in the normal text colour (the owner finds blue links distracting); follows theme changes.
// Qt colours a link when it parses the text, so the colour goes into the text itself.
struct Link : QLabel {
    QString label;
    explicit Link(const QString &t) : label(t) { tint(); }
    void tint()
    {
        const QString html = QString("<a href=\"#\" style=\"color:%1\">%2</a>").arg(palette().color(QPalette::WindowText).name(), label.toHtmlEscaped());
        if (text() != html)
            setText(html);
    }
    void changeEvent(QEvent *e) override
    {
        QLabel::changeEvent(e);
        if (e->type() == QEvent::PaletteChange)
            tint();
    }
};

static QLabel *link(const QString &text)
{
    auto *l = new Link(text);
    l->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    l->setCursor(Qt::PointingHandCursor);
    return l;
}

Window::Window()
{
    setWindowTitle("Karry");
    const int em = fontMetrics().height();
    setMinimumWidth(28 * em); // narrower and the status line wraps into the rows above it
    resize(30 * em, 36 * em);
    m_cli = new Cli(this);
    m_lastDir = QSettings().value("lastDir", QDir::homePath()).toString();
    if (!QFileInfo(m_lastDir).isDir())
        m_lastDir = QDir::homePath();
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(300);

    pick.save = [](QWidget *w, const QString &dir, const QString &name) { return QFileDialog::getSaveFileName(w, i18n("Export settings"), dir + "/" + name, i18n("Karry files (*.karry)")); };
    pick.open = [](QWidget *w, const QString &dir) { return QFileDialog::getOpenFileName(w, i18n("Import settings"), dir, i18n("Karry files (*.karry)")); };
    pick.folder = [](QWidget *w, const QString &dir) { return QFileDialog::getExistingDirectory(w, i18n("Choose the Karry folder"), dir); };
    pick.gitUrl = [](QWidget *w) { return QInputDialog::getText(w, i18n("Git repository"), i18n("Repository address:")); };

    m_bar = new KMessageWidget;
    m_bar->setCloseButtonVisible(true);
    m_bar->setFocusPolicy(Qt::NoFocus);
    m_bar->setWordWrap(true);
    m_bar->setMessageType(KMessageWidget::Error); // the bar is for errors only
    m_bar->hide();
    m_noteTimer.setSingleShot(true);
    connect(&m_noteTimer, &QTimer::timeout, this, [this] {
        m_note.clear();
        m_undoId.clear();
        updateLine();
    });

    auto *heading = new QLabel(i18n("Choose what to include"));
    QFont hf = heading->font();
    hf.setBold(true);
    hf.setPointSizeF(hf.pointSizeF() * 1.2);
    heading->setFont(hf);

    m_tree = new QTreeWidget;
    m_tree->setHeaderHidden(true);
    m_tree->setSelectionMode(QAbstractItemView::NoSelection);
    m_tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_tree->setAccessibleName(i18n("Settings to include"));
    m_tree->setMinimumHeight(10 * em);

    m_syncBox = new QCheckBox(i18n("Keep in sync with a folder"));
    m_folder = new QLabel;
    m_folder->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto *change = new QPushButton(i18n("Change…"));
    auto *changeMenu = new QMenu(change);
    changeMenu->addAction(QIcon::fromTheme("folder-open"), i18n("Choose a folder…"), this, [this] {
        const QString d = pick.folder(this, m_info["config"].toObject()["path"].toString());
        if (!d.isEmpty())
            m_cli->run({"init", "--folder", d}, this, [this](const QJsonValue &) { reload(); }, [this](const QString &e) { message(e, true); reload(); });
    });
    changeMenu->addAction(QIcon::fromTheme("vcs-normal"), i18n("Use a git repository…"), this, [this] {
        const QString url = pick.gitUrl(this).trimmed();
        if (!url.isEmpty())
            m_cli->run({"init", "--git", url}, this, [this](const QJsonValue &) { reload(); }, [this](const QString &e) { message(e, true); reload(); });
    });
    change->setMenu(changeMenu);
    auto *syncNow = new QPushButton(QIcon::fromTheme("view-refresh"), i18n("Sync now"));
    m_folderRow = new QWidget;
    m_folderRow->hide(); // shown once info says a folder is set up
    auto *fr = new QHBoxLayout(m_folderRow);
    fr->setContentsMargins(0, 0, 0, 0);
    fr->addWidget(m_folder, 1);
    fr->addWidget(change);
    fr->addWidget(syncNow);

    m_line = new QLabel;
    m_line->setForegroundRole(QPalette::PlaceholderText);
    m_line->setWordWrap(true);
    m_line->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_line->setMinimumHeight(fontMetrics().height()); // a message appearing never moves what is below
    m_undoNow = link(i18n("Undo"));
    m_undoNow->hide();
    auto *undoLink = link(i18n("Undo older changes…"));

    auto *import = new QPushButton(QIcon::fromTheme("document-import"), i18n("Import…"));
    m_export = new QPushButton(QIcon::fromTheme("document-export"), i18n("Export…"));

    const QList<QPair<QObject *, const char *>> names = {{m_tree, "tree"}, {m_syncBox, "syncBox"}, {m_folderRow, "folderRow"}, {m_folder, "folder"}, {m_line, "line"}, {m_bar, "bar"},
        {m_export, "export"}, {import, "import"}, {syncNow, "syncNow"}, {change, "change"}, {undoLink, "undoLink"}, {m_undoNow, "undoNow"}};
    for (const auto &n : names)
        n.first->setObjectName(n.second); // tests find widgets by these
    auto *central = new QWidget;
    auto *v = new QVBoxLayout(central);
    const int pad = style()->pixelMetric(QStyle::PM_LayoutLeftMargin) + em / 2;
    v->setContentsMargins(pad, pad, pad, pad);
    v->setSpacing(em / 2);
    v->addWidget(heading);
    v->addWidget(m_bar);
    v->addWidget(m_tree, 1);
    auto *status = new QHBoxLayout;
    status->addWidget(m_line, 1);
    status->addWidget(m_undoNow);
    status->addWidget(undoLink);
    v->addLayout(status);
    v->addWidget(m_folderRow); // right above the switch that shows it
    auto *bottom = new QHBoxLayout; // one compact row: the sync switch on the left, the two actions on the right
    bottom->addWidget(m_syncBox);
    bottom->addStretch(1);
    bottom->addWidget(import);
    bottom->addWidget(m_export);
    v->addLayout(bottom);
    setCentralWidget(central);
    m_controls = {m_tree, m_syncBox, m_folderRow, undoLink, import, m_export};

    connect(m_cli, &Cli::failed, this, [this](const QString &e) { message(e, true); });
    connect(m_cli, &Cli::busyChanged, this, [this](bool busy) { setBusy(busy); });
    connect(m_tree, &QTreeWidget::itemChanged, this, [this] {
        if (!m_loading) {
            m_edits++;
            m_saveTimer.start();
        }
    });
    m_tree->viewport()->installEventFilter(this);
    m_tree->installEventFilter(this); // keeps the tree unanimated: an animating QTreeView ignores clicks on the arrows
    m_tree->setAnimated(false);
    connect(&m_saveTimer, &QTimer::timeout, this, &Window::saveSelection);
    connect(m_undoNow, &QLabel::linkActivated, this, [this] { undo(m_undoId); });
    connect(m_export, &QPushButton::clicked, this, &Window::exportFile);
    connect(import, &QPushButton::clicked, this, &Window::import);
    connect(syncNow, &QPushButton::clicked, this, [this] {
        flush();
        m_work = i18n("Syncing…");
        updateLine();
        review({"sync"}, i18n("Sync"), i18n("Sync"));
    });
    connect(undoLink, &QLabel::linkActivated, this, &Window::undoDialog);
    connect(m_syncBox, &QCheckBox::clicked, this, &Window::enableFolder);
    reload();
}

void Window::setBusy(bool busy)
{
    for (QWidget *w : m_controls)
        w->setEnabled(!busy);
    if (busy) {
        m_note.clear(); // a new job starts: the last message is old news
        m_undoId.clear();
        updateLine();
    } else {
        m_work.clear();
        updateLine();
        if (m_closing)
            close();
    }
}

void Window::closeEvent(QCloseEvent *e)
{
    flush();
    if (m_cli->busy()) { // let the running job finish: stopping karry-cli halfway could leave files half-written
        m_closing = true;
        m_work = i18n("Finishing, then closing…");
        updateLine();
        e->ignore();
        return;
    }
    e->accept();
}

// Errors stay in the red bar until closed; everything else is a short note in the status line.
void Window::message(const QString &text, bool error, const QString &undoId)
{
    if (error) {
        m_bar->setText(text);
        m_bar->animatedShow();
        return;
    }
    m_note = text;
    m_undoId = undoId;
    m_noteTimer.start(undoId.isEmpty() ? 6000 : 15000);
    updateLine();
}

// Tree rows: one click (on the box or the label) toggles once, a double click is two clicks, and nothing expands
// except the arrow. The view's own handling is bypassed; it guessed differently for boxes, labels and double clicks.
bool Window::eventFilter(QObject *o, QEvent *e)
{
    const auto t = e->type();
    if (o == m_tree && (t == QEvent::Polish || t == QEvent::StyleChange))
        QMetaObject::invokeMethod(m_tree, [this] { m_tree->setAnimated(false); }, Qt::QueuedConnection); // after Breeze polishes it on
    if (o != m_tree->viewport() || (t != QEvent::MouseButtonPress && t != QEvent::MouseButtonDblClick && t != QEvent::MouseButtonRelease))
        return QMainWindow::eventFilter(o, e);
    auto *m = static_cast<QMouseEvent *>(e);
    QTreeWidgetItem *it = m->button() == Qt::LeftButton ? m_tree->itemAt(m->position().toPoint()) : nullptr;
    if (!it || !(it->flags() & Qt::ItemIsUserCheckable) || !m_tree->visualItemRect(it).contains(m->position().toPoint()))
        return false; // the arrow, empty space, locked rows: the view's business
    if (t != QEvent::MouseButtonRelease)
        m_pressed = it;
    else if (std::exchange(m_pressed, nullptr) == it)
        it->setCheckState(0, it->checkState(0) == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    return true;
}

// The one place the status line is composed
void Window::updateLine()
{
    const bool on = m_folderRow->isVisibleTo(this);
    QString t;
    if (!m_work.isEmpty())
        t = m_work;
    else if (!m_note.isEmpty())
        t = m_note;
    else if (on && m_incoming > 0)
        t = i18np("%1 change from %2", "%1 changes from %2", m_incoming, m_incomingFrom);
    else if (on)
        t = m_last;
    m_line->setText(t);
    m_undoNow->setVisible(!m_note.isEmpty() && !m_undoId.isEmpty() && m_work.isEmpty());
}

QString Window::lastSynced() const
{
    const QJsonObject cfg = m_info["config"].toObject();
    QFile f(cfg["path"].toString() + "/machines/" + m_info["machine"].toObject()["id"].toString() + "/manifest.json");
    if (!f.open(QIODevice::ReadOnly))
        return i18n("Not synced yet");
    const QJsonObject m = QJsonDocument::fromJson(f.readAll()).object();
    const QDateTime t = QDateTime::fromString(m["last_sync"].toString(m["created"].toString()).left(19) + "Z", Qt::ISODate).toLocalTime();
    if (!t.isValid())
        return i18n("Not synced yet");
    const qint64 days = t.date().daysTo(QDate::currentDate());
    const QString time = QLocale().toString(t.time(), QLocale::ShortFormat);
    return i18n("Last synced: %1", days == 0 ? i18n("today %1", time) : days == 1 ? i18n("yesterday %1", time) : QLocale().toString(t, QLocale::ShortFormat));
}

// info and status run side by side; a newer reload makes older answers obsolete
void Window::reload(bool checkIncoming)
{
    const int gen = ++m_gen;
    const int edits = m_edits;
    const bool saving = m_saves || m_saveTimer.isActive();
    m_cli->run({"info"}, this, [=, this](const QJsonValue &i) {
        if (gen != m_gen)
            return;
        m_info = i.toObject();
        applyInfo();
        if (checkIncoming && m_folderRow->isVisibleTo(this))
            m_cli->run({"sync", "--dry-run"}, this, [=, this](const QJsonValue &r) {
                const QJsonArray inc = r.toObject()["incoming"].toArray();
                if (gen != m_gen || inc.isEmpty())
                    return;
                m_incoming = inc.size();
                m_incomingFrom = inc[0].toObject()["machine"].toString();
                updateLine();
            }, [=, this](const QString &) { /* offline or no access: the line just shows the last sync */ }, true);
    }, [=, this](const QString &e) {
        if (gen == m_gen)
            message(e, true);
    }, true);
    m_cli->run({"status"}, this, [=, this](const QJsonValue &s) {
        if (gen != m_gen)
            return;
        // an answer older than the user's last tick must not undo it
        const bool keep = saving || edits != m_edits || m_saves || m_saveTimer.isActive();
        const QJsonArray mine = keep ? selection() : QJsonArray();
        m_status = s.toObject();
        if (keep)
            m_status["exclude"] = mine;
        for (const QJsonValue &c : m_status["categories"].toArray())
            m_cats[c["id"].toString()] = c;
        fillTree();
        if (!m_tree->topLevelItemCount())
            message(i18n("Karry found no settings to include on this computer."), true);
    }, [=, this](const QString &e) {
        if (gen == m_gen)
            message(e, true);
    }, true);
}

void Window::applyInfo()
{
    m_incoming = 0;
    const QJsonObject cfg = m_info["config"].toObject();
    const bool on = !m_info["config"].isNull() && cfg["kind"].toString() != "none";
    m_syncBox->setChecked(on);
    m_folderRow->setVisible(on);
    if (on) {
        m_folder->setText(cfg["kind"].toString() == "git" ? i18n("Git: %1", cfg["url"].toString()) : tilde(cfg["path"].toString()));
        m_folder->setToolTip(cfg["kind"].toString() == "git" ? cfg["url"].toString() : cfg["path"].toString());
        m_last = lastSynced();
    }
    if (!m_info["config_error"].isNull())
        message(i18n("Karry's settings file was damaged and is ignored: %1", m_info["config_error"].toString()), true);
    updateLine();
}

void Window::enableFolder(bool on)
{
    flush();
    m_cli->run(on ? QStringList{"init", "--local"} : QStringList{"init", "--none"}, this, [this](const QJsonValue &) { reload(); },
               [this](const QString &e) { message(e, true); reload(); });
}

void Window::fillTree()
{
    m_loading = true;
    QSet<QString> open;
    for (int i = 0; i < m_tree->topLevelItemCount(); i++)
        if (m_tree->topLevelItem(i)->isExpanded())
            open << m_tree->topLevelItem(i)->data(0, IdRole).toString();
    m_tree->clear();
    QStringList off;
    for (const QJsonValue &x : m_status["exclude"].toArray())
        off << x.toString();
    for (const QJsonValue &cv : m_status["categories"].toArray()) {
        const QJsonObject c = cv.toObject();
        const QString id = c["id"].toString(), name = c["name"].toString();
        const QJsonArray files = c["files"].toArray();
        const bool locked = id == "displays" || id == "secrets";
        if (files.isEmpty() && !locked)
            continue;
        auto *it = new QTreeWidgetItem(m_tree);
        it->setData(0, IdRole, id);
        if (locked) {
            it->setText(0, id == "secrets" ? i18n("%1 (never copied)", name) : i18n("%1 (this computer only)", name));
            it->setIcon(0, QIcon::fromTheme("object-locked"));
            it->setFlags(Qt::NoItemFlags);
            it->setToolTip(0, id == "secrets" ? i18n("Passwords, wallets and accounts are never included.") : i18n("Monitor settings belong to this computer and stay here."));
            continue;
        }
        it->setText(0, name);
        it->setIcon(0, QIcon::fromTheme(c["icon"].toString()));
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
        for (const QJsonValue &fv : files) {
            const int n = fv["count"].toInt(1);
            auto *child = new QTreeWidgetItem(it, {n > 1 ? i18np("%2 — %1 file", "%2 — %1 files", n, fv["label"].toString()) : fv["label"].toString()});
            child->setData(0, IdRole, fv["path"].toString());
            child->setToolTip(0, fv["label"].toString());
            child->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
            child->setCheckState(0, covers(off, id, fv["path"].toString()) ? Qt::Unchecked : Qt::Checked);
        }
        it->setExpanded(open.contains(id));
    }
    m_loading = false;
}

// a closing window waits for the last quiet save
void Window::finishClosing()
{
    if (m_closing)
        QTimer::singleShot(0, this, [this] { if (!m_cli->busy()) close(); });
}

void Window::flush()
{
    if (m_saveTimer.isActive()) {
        m_saveTimer.stop();
        saveSelection();
    }
}

// The tree only knows the rows it shows: anything else already switched off in the settings stays as it was.
QJsonArray Window::selection() const
{
    QSet<QString> shown;
    QJsonArray off;
    for (int i = 0; i < m_tree->topLevelItemCount(); i++) {
        auto *it = m_tree->topLevelItem(i);
        if (!it->childCount())
            continue;
        shown << it->data(0, IdRole).toString();
        for (int k = 0; k < it->childCount(); k++)
            shown << it->child(k)->data(0, IdRole).toString();
        if (it->checkState(0) == Qt::Unchecked) {
            off << it->data(0, IdRole).toString();
            continue;
        }
        for (int k = 0; k < it->childCount(); k++)
            if (it->child(k)->checkState(0) == Qt::Unchecked)
                off << it->child(k)->data(0, IdRole).toString();
    }
    for (const QJsonValue &x : m_status["exclude"].toArray())
        if (!shown.contains(x.toString()))
            off << x;
    return off;
}

void Window::saveSelection()
{
    const QJsonArray off = selection();
    m_status["exclude"] = off;
    m_saves++;
    m_cli->run({"config", "--exclude", json(off)}, this, [this](const QJsonValue &) { m_saves--; finishClosing(); }, [this](const QString &e) { m_saves--; message(e, true); reload(false); }, false, true);
}

void Window::exportFile()
{
    flush();
    const QString name = "kde-setup-" + QDate::currentDate().toString(Qt::ISODate) + ".karry";
    QString f = pick.save(this, m_lastDir, name);
    if (f.isEmpty())
        return;
    if (!f.endsWith(".karry"))
        f += ".karry";
    m_lastDir = QFileInfo(f).absolutePath();
    QSettings().setValue("lastDir", m_lastDir);
    m_work = i18n("Exporting…");
    updateLine();
    m_cli->run({"export", f}, this, [this, f](const QJsonValue &) { message(i18n("Saved %1", tilde(f)), false); });
}

void Window::import()
{
    const QString f = pick.open(this, m_lastDir);
    if (f.isEmpty())
        return;
    m_lastDir = QFileInfo(f).absolutePath();
    QSettings().setValue("lastDir", m_lastDir);
    m_work = i18n("Reading…");
    updateLine();
    review({"restore", f}, i18n("Import"), i18n("Import"));
}

// Dry run first; nothing is written until the person accepts what is listed.
void Window::review(const QStringList &args, const QString &title, const QString &action)
{
    m_cli->run(args + QStringList{"--dry-run"}, this, [=, this](const QJsonValue &v) {
        const QJsonObject r = v.toObject();
        const bool isSync = args.value(0) == "sync";
        QJsonArray wins;
        if (Confirm::needed(r)) {
            Confirm d(r, m_cats, title, action, this);
            if (d.exec() != QDialog::Accepted)
                return;
            wins = d.remoteWins();
        } else if (r["plan"].toObject()["changes"].toArray().isEmpty() && !isSync) {
            message(i18n("Nothing to change on this computer."), false);
            return;
        }
        QStringList apply = args;
        if (isSync)
            apply << "--remote-wins" << json(wins);
        m_cli->run(apply, this, [this](const QJsonValue &a) { applied(a.toObject()); });
    });
}

void Window::applied(const QJsonObject &r)
{
    QString text = r["published"].isArray() ? i18n("Synced.") : i18n("Imported.");
    if (r["plan"].toObject()["needs_logout"].toBool())
        text += " " + i18n("Log out and back in to finish.");
    for (const QJsonValue &w : r["warnings"].toArray()) { // a reload tool that failed: the look may need a new login
        if (w.toString().startsWith("command failed")) {
            text += " " + i18n("Some live updates failed; log out and back in if the look is unchanged.");
            break;
        }
    }
    message(text, false, r["snapshot"].toObject()["id"].toString());
    reload(false);
}

void Window::undoDialog()
{
    m_cli->run({"snapshots"}, this, [this](const QJsonValue &v) {
        QDialog d(this);
        d.setWindowTitle(i18n("Undo older changes"));
        auto *col = new QVBoxLayout(&d);
        auto *intro = new QLabel(i18n("Karry saves a snapshot before every import or sync. Pick one to put those files back."));
        intro->setWordWrap(true);
        col->addWidget(intro);
        auto *list = new QListWidget;
        const QJsonArray snaps = v.toArray();
        for (int i = 0; i < snaps.size(); i++) { // newest first
            const QJsonObject s = snaps[i].toObject();
            const QDateTime t = QDateTime::fromString(s["created"].toString().left(19) + "Z", Qt::ISODate);
            auto *it = new QListWidgetItem(i18n("%1 · %2 (%3 files)", QLocale().toString(t.toLocalTime(), QLocale::ShortFormat), s["label"].toString(), s["files"].toArray().size()), list);
            it->setData(IdRole, s["id"].toString());
        }
        list->setCurrentRow(0);
        col->addWidget(list, 1);
        auto *box = new QDialogButtonBox(QDialogButtonBox::Cancel);
        auto *ok = box->addButton(i18n("Undo"), QDialogButtonBox::AcceptRole);
        ok->setEnabled(list->count() > 0);
        connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
        connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        col->addWidget(box);
        d.resize(28 * fontMetrics().height(), 18 * fontMetrics().height());
        if (d.exec() == QDialog::Accepted && list->currentItem())
            undo(list->currentItem()->data(IdRole).toString());
    });
}

void Window::undo(const QString &id)
{
    m_cli->run({"undo", id}, this, [this](const QJsonValue &r) {
        message(r.toObject()["needs_logout"].toBool() ? i18n("Undone. Log out and back in to finish.") : i18n("Undone."), false);
        reload(false);
    });
}
