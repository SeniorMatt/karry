#include "window.h"
#include "confirm.h"
#include <KLocalizedString>
#include <KMessageWidget>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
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
static QLabel *link(const QString &text)
{
    auto *l = new QLabel(QString("<a href=\"#\">%1</a>").arg(text.toHtmlEscaped()));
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
    m_bar->hide();
    m_barTimer.setSingleShot(true);
    connect(&m_barTimer, &QTimer::timeout, m_bar, &KMessageWidget::animatedHide);
    m_undo = new QAction(QIcon::fromTheme("edit-undo"), i18n("Undo"), this);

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
    auto *fr = new QHBoxLayout(m_folderRow);
    fr->setContentsMargins(0, 0, 0, 0);
    fr->addWidget(m_folder, 1);
    fr->addWidget(change);
    fr->addWidget(syncNow);

    m_line = new QLabel;
    m_line->setForegroundRole(QPalette::PlaceholderText);
    m_line->setWordWrap(true);
    m_line->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto *undoLink = link(i18n("Undo older changes…"));
    auto *uninstallLink = link(i18n("Uninstall Karry…"));

    auto *import = new QPushButton(QIcon::fromTheme("document-import"), i18n("Import…"));
    m_export = new QPushButton(QIcon::fromTheme("document-export"), i18n("Export…"));
    m_export->setDefault(true);
    auto *box = new QDialogButtonBox;
    box->addButton(import, QDialogButtonBox::ActionRole);
    box->addButton(m_export, QDialogButtonBox::ActionRole);

    const QList<QPair<QObject *, const char *>> names = {{m_tree, "tree"}, {m_syncBox, "syncBox"}, {m_folderRow, "folderRow"}, {m_folder, "folder"}, {m_line, "line"}, {m_bar, "bar"},
        {m_export, "export"}, {import, "import"}, {syncNow, "syncNow"}, {change, "change"}, {undoLink, "undoLink"}, {uninstallLink, "uninstallLink"}};
    for (const auto &n : names)
        n.first->setObjectName(n.second); // tests find widgets by these
    auto *central = new QWidget;
    auto *v = new QVBoxLayout(central);
    const int pad = style()->pixelMetric(QStyle::PM_LayoutLeftMargin) + em; // room to breathe, like a System Settings page
    v->setContentsMargins(pad, pad, pad, pad);
    v->setSpacing(em / 2);
    v->addWidget(heading);
    v->addWidget(m_bar);
    v->addWidget(m_tree, 1);
    v->addWidget(m_syncBox);
    v->addWidget(m_folderRow);
    auto *status = new QHBoxLayout;
    status->addWidget(m_line, 1);
    status->addWidget(undoLink);
    status->addWidget(uninstallLink);
    v->addLayout(status);
    v->addWidget(box);
    setCentralWidget(central);
    m_controls = {m_tree, m_syncBox, m_folderRow, undoLink, uninstallLink, import, m_export};

    connect(m_cli, &Cli::failed, this, [this](const QString &e) { message(e, true); });
    connect(m_cli, &Cli::busyChanged, this, [this](bool busy) { setBusy(busy); });
    connect(m_tree, &QTreeWidget::itemChanged, this, [this] {
        if (!m_loading)
            m_saveTimer.start();
    });
    // clicking a label ticks its box: the press remembers the state, the click toggles if the view did not
    auto pressed = std::make_shared<Qt::CheckState>(Qt::Unchecked);
    connect(m_tree, &QTreeWidget::itemPressed, this, [pressed](QTreeWidgetItem *it) { *pressed = it->checkState(0); });
    connect(m_tree, &QTreeWidget::itemClicked, this, [pressed](QTreeWidgetItem *it) {
        if (it->flags() & Qt::ItemIsUserCheckable && it->checkState(0) == *pressed)
            it->setCheckState(0, *pressed == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    });
    connect(&m_saveTimer, &QTimer::timeout, this, &Window::saveSelection);
    connect(m_undo, &QAction::triggered, this, [this] {
        m_cli->run({"undo", m_undoId}, this, [this](const QJsonValue &) {
            message(i18n("Undone. Log out and back in to finish."), false);
            reload(false);
        });
    });
    connect(m_export, &QPushButton::clicked, this, &Window::exportFile);
    connect(import, &QPushButton::clicked, this, &Window::import);
    connect(syncNow, &QPushButton::clicked, this, [this] {
        flush();
        m_work = i18n("Syncing…");
        updateLine();
        review({"sync"}, i18n("Sync"), i18n("Sync"));
    });
    connect(undoLink, &QLabel::linkActivated, this, &Window::undoDialog);
    connect(uninstallLink, &QLabel::linkActivated, this, &Window::uninstall);
    connect(m_syncBox, &QCheckBox::clicked, this, &Window::enableFolder);
    reload();
}

void Window::setBusy(bool busy)
{
    for (QWidget *w : m_controls)
        w->setEnabled(!busy);
    if (!busy) {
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

void Window::message(const QString &text, bool error, const QString &undoId)
{
    m_undoId = undoId;
    m_bar->removeAction(m_undo);
    if (!undoId.isEmpty())
        m_bar->addAction(m_undo);
    m_bar->setWordWrap(error); // wrapping puts the buttons on a second row; keep short messages on one line
    m_bar->setMessageType(error ? KMessageWidget::Error : KMessageWidget::Positive);
    m_bar->setText(text);
    m_bar->animatedShow();
    if (error)
        m_barTimer.stop();
    else
        m_barTimer.start(undoId.isEmpty() ? 4000 : 15000);
}

// The one place the status line is composed
void Window::updateLine()
{
    const bool on = m_folderRow->isVisibleTo(this);
    QString t;
    if (!m_work.isEmpty())
        t = m_work;
    else if (on && m_incoming > 0)
        t = i18np("%1 change from %2", "%1 changes from %2", m_incoming, m_incomingFrom);
    else if (on)
        t = m_last;
    m_line->setText(t);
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
        m_status = s.toObject();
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
void Window::saveSelection()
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
    m_status["exclude"] = off;
    m_cli->run({"config", "--exclude", json(off)}, this, [this](const QJsonValue &) { finishClosing(); }, [this](const QString &e) { message(e, true); reload(false); }, false, true);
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
            m_cli->run({"undo", list->currentItem()->data(IdRole).toString()}, this, [this](const QJsonValue &) {
                message(i18n("Undone. Log out and back in to finish."), false);
                reload(false);
            });
    });
}

void Window::uninstall()
{
    QDialog d(this);
    d.setWindowTitle(i18n("Uninstall Karry"));
    auto *v = new QVBoxLayout(&d);
    auto *intro = new QLabel(i18n("These Karry files will be removed. Your KDE settings and the sync folder are never touched."));
    intro->setWordWrap(true);
    auto *paths = new QPlainTextEdit;
    paths->setReadOnly(true);
    paths->setLineWrapMode(QPlainTextEdit::NoWrap);
    paths->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    auto *keep = new QCheckBox(i18n("Keep snapshots"));
    keep->setChecked(true);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *remove = box->addButton(i18n("Uninstall"), QDialogButtonBox::AcceptRole);
    remove->setIcon(QIcon::fromTheme("edit-delete"));
    remove->setEnabled(false);
    // only the newest answer counts; a failure shows here, not behind the dialog
    auto serial = std::make_shared<int>(0);
    auto list = [&, serial] {
        const int n = ++*serial;
        remove->setEnabled(false);
        m_cli->run(keep->isChecked() ? QStringList{"uninstall", "--keep-snapshots"} : QStringList{"uninstall"}, &d, [=, &d](const QJsonValue &a) {
            if (n != *serial)
                return;
            QStringList l;
            for (const QJsonValue &p : a.toArray())
                l << p.toString();
            paths->setPlainText(l.isEmpty() ? i18n("Nothing to remove.") : l.join('\n'));
            remove->setEnabled(true);
        }, [=](const QString &e) {
            if (n == *serial)
                paths->setPlainText(e);
        }, true);
    };
    list();
    connect(keep, &QCheckBox::toggled, &d, list);
    connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    for (QWidget *w : QList<QWidget *>{intro, paths, keep, box})
        v->addWidget(w);
    d.resize(32 * fontMetrics().height(), 18 * fontMetrics().height());
    if (d.exec() != QDialog::Accepted)
        return;
    QStringList args = {"uninstall", "--yes"};
    if (keep->isChecked())
        args << "--keep-snapshots";
    m_cli->run(args, this, [this](const QJsonValue &) {
        const QString exe = QCoreApplication::applicationFilePath(), appimage = qEnvironmentVariable("APPIMAGE");
        if (exe.startsWith("/usr/"))
            QMessageBox::information(this, i18n("Karry's data was removed"), i18n("To remove the program itself, uninstall the Karry package with your package manager."));
        else if (!appimage.isEmpty()) {
            if (QMessageBox::question(this, i18n("Karry's data was removed"), i18n("Delete the AppImage too?\n\n%1", appimage)) == QMessageBox::Yes)
                QFile::remove(appimage);
        } else
            QMessageBox::information(this, i18n("Karry's data was removed"), i18n("You can delete the program normally."));
        QApplication::quit();
    });
}
