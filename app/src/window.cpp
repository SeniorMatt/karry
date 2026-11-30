#include "window.h"
#include "confirm.h"
#include <KLocalizedString>
#include <KMessageWidget>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

static const QStringList kLocked = {"displays", "secrets"};
enum { IdRole = Qt::UserRole };

static QString tilde(QString p)
{
    return p.startsWith(QDir::homePath()) ? "~" + p.mid(QDir::homePath().size()) : p;
}

Window::Window()
{
    setWindowTitle("Karry");
    resize(520, 640);
    m_cli = new Cli(this);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(300);

    m_bar = new KMessageWidget;
    m_bar->setWordWrap(true);
    m_bar->setCloseButtonVisible(true);
    for (auto *l : m_bar->findChildren<QLabel *>()) {
        l->setTextInteractionFlags(Qt::NoTextInteraction);
        l->setFocusPolicy(Qt::NoFocus);
    }
    m_bar->setFocusPolicy(Qt::NoFocus);
    m_barTimer.setSingleShot(true);
    connect(&m_barTimer, &QTimer::timeout, m_bar, &KMessageWidget::animatedHide);
    m_bar->hide();
    m_undo = new QAction(QIcon::fromTheme("edit-undo"), i18n("Undo"), this);

    m_tree = new QTreeWidget;
    m_tree->setHeaderHidden(true);
    m_tree->setIconSize({16, 16});
    m_tree->setSelectionMode(QAbstractItemView::NoSelection);
    m_tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_line = new QLabel;
    m_line->setForegroundRole(QPalette::PlaceholderText);
    m_line->setWordWrap(true);

    m_folder = new QLabel;
    m_folder->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto *change = new QPushButton(i18n("Change…"));
    m_syncBox = new QCheckBox(i18n("Sync with other computers"));
    m_git = new QPushButton(i18n("Use a git repository instead…"));
    m_git->setFlat(true);
    m_git->setCursor(Qt::PointingHandCursor);
    m_git->setStyleSheet("QPushButton { color: palette(link); text-align: left; padding: 0 0 0 24px; } QPushButton:hover { text-decoration: underline; }");

    m_backup = new QToolButton;
    m_backup->setText(i18n("Back up"));
    m_backup->setPopupMode(QToolButton::MenuButtonPopup);
    QPalette p = m_backup->palette();
    p.setColor(QPalette::Button, p.color(QPalette::Highlight));
    p.setColor(QPalette::ButtonText, p.color(QPalette::HighlightedText));
    m_backup->setPalette(p);
    auto *backupMenu = new QMenu(m_backup);
    backupMenu->addAction(QIcon::fromTheme("document-export"), i18n("Export to a .karry file…"), this, [this] {
        const QString f = QFileDialog::getSaveFileName(this, i18n("Export setup"), QDir::homePath() + "/kde-setup-" + QDate::currentDate().toString(Qt::ISODate) + ".karry", i18n("Karry files (*.karry)"));
        if (!f.isEmpty())
            m_cli->run({"export", f}, this, [this, f](const QJsonValue &) { message(i18n("Saved %1.", QFileInfo(f).dir() == QDir::home() ? QFileInfo(f).fileName() + i18n(" to your home folder") : tilde(f)), false); });
    });
    m_backup->setMenu(backupMenu);
    m_restore = new QPushButton(i18n("Restore…"));
    m_sync = new QPushButton(i18n("Sync"));
    auto *restoreMenu = new QMenu(m_restore);
    restoreMenu->addAction(i18n("From the folder"), this, [this] { restore({}); });
    restoreMenu->addAction(i18n("From a .karry file…"), this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, i18n("Restore from file"), QDir::homePath(), i18n("Karry files (*.karry)"));
        if (!f.isEmpty())
            restore(f);
    });
    restoreMenu->addSeparator();
    restoreMenu->addAction(QIcon::fromTheme("view-history"), i18n("Undo an earlier restore…"), this, &Window::undoDialog);
    m_restore->setMenu(restoreMenu);
    m_backup->setMinimumHeight(m_restore->sizeHint().height());

    auto *uninstallLink = new QPushButton(i18n("Uninstall Karry…"));
    uninstallLink->setFlat(true);
    uninstallLink->setCursor(Qt::PointingHandCursor);
    uninstallLink->setStyleSheet("QPushButton { color: palette(link); padding: 0; } QPushButton:hover { text-decoration: underline; }");
    connect(uninstallLink, &QPushButton::clicked, this, &Window::uninstall);

    auto *central = new QWidget;
    auto *v = new QVBoxLayout(central);
    auto *folder = new QHBoxLayout;
    folder->addWidget(m_folder, 1);
    folder->addWidget(change);
    v->addLayout(folder);
    v->addWidget(m_syncBox);
    v->addWidget(m_git);
    v->addSpacing(6);
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(m_backup);
    for (auto *b : {m_restore, m_sync})
        buttons->addWidget(b);
    buttons->addStretch(1);
    v->addLayout(buttons);
    v->addWidget(m_bar);
    v->addWidget(m_tree, 1);
    auto *bottom = new QHBoxLayout;
    bottom->addWidget(m_line, 1);
    bottom->addWidget(uninstallLink);
    v->addLayout(bottom);
    setCentralWidget(central);

    connect(m_cli, &Cli::failed, this, [this](const QString &e) { message(e, true); });
    connect(m_cli, &Cli::busyChanged, this, [this](bool busy) {
        for (auto *b : std::initializer_list<QWidget *>{m_backup, m_restore, m_sync, m_git})
            b->setEnabled(!busy);
        if (!busy && !m_info.isEmpty())
            m_line->setText(lastBackup());
    });
    connect(m_tree, &QTreeWidget::itemChanged, this, [this] {
        if (!m_loading)
            m_saveTimer.start();
    });
    connect(&m_saveTimer, &QTimer::timeout, this, &Window::saveSelection);
    connect(m_undo, &QAction::triggered, this, [this] {
        m_cli->run({"undo", m_undoId}, this, [this](const QJsonValue &) {
            message(i18n("Undone. Log out and back in to finish."), false);
            reload();
        });
    });
    connect(m_backup, &QToolButton::clicked, this, [this] { m_line->setText(i18n("Backing up…")); m_cli->run({"backup"}, this, [this](const QJsonValue &) { reload(); }); });
    connect(m_sync, &QPushButton::clicked, this, &Window::sync);
    connect(change, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, i18n("Choose the Karry folder"), m_info["config"].toObject()["path"].toString());
        if (!d.isEmpty())
            m_cli->run({"init", "--folder", d}, this, [this](const QJsonValue &) { reload(); });
    });
    connect(m_syncBox, &QCheckBox::toggled, this, [this](bool on) {
        m_cli->run({"config", "--sync", on ? "on" : "off"}, this, [this](const QJsonValue &) { reload(); });
    });
    connect(m_git, &QPushButton::clicked, this, [this] {
        const QString url = QInputDialog::getText(this, i18n("Git repository"), i18n("Repository address:")).trimmed();
        if (!url.isEmpty())
            m_cli->run({"init", "--git", url}, this, [this](const QJsonValue &) { reload(); });
    });
    reload();
}

void Window::message(const QString &text, bool error, const QString &undoId)
{
    m_undoId = undoId;
    m_bar->removeAction(m_undo);
    if (!undoId.isEmpty())
        m_bar->addAction(m_undo);
    m_bar->setMessageType(error ? KMessageWidget::Error : KMessageWidget::Positive);
    m_bar->setText(text);
    m_bar->animatedShow();
    if (error)
        m_barTimer.stop();
    else
        m_barTimer.start(undoId.isEmpty() ? 4000 : 15000);
}

QString Window::lastBackup() const
{
    QFile f(m_info["config"].toObject()["path"].toString() + "/machines/" + m_info["machine"].toObject()["id"].toString() + "/manifest.json");
    if (!f.open(QIODevice::ReadOnly))
        return i18n("Not backed up yet");
    const QJsonObject m = QJsonDocument::fromJson(f.readAll()).object();
    const QDateTime t = QDateTime::fromString(m["last_sync"].toString(m["created"].toString()).left(19) + "Z", Qt::ISODate).toLocalTime();
    const qint64 days = t.date().daysTo(QDate::currentDate());
    const QString time = QLocale().toString(t.time(), QLocale::ShortFormat);
    const QString when = days == 0 ? i18n("today %1", time) : days == 1 ? i18n("yesterday %1", time) : QLocale().toString(t, QLocale::ShortFormat);
    return m_info["config"].toObject()["sync"].toBool() ? i18n("Last synced: %1", when) : i18n("Last backup: %1", when);
}

void Window::reload()
{
    m_cli->run({"info"}, this, [this](const QJsonValue &i) {
        m_info = i.toObject();
        if (m_info["config"].isNull()) { // first run: keep everything in ~/Karry
            m_cli->run({"init", "--local"}, this, [this](const QJsonValue &) { reload(); });
            return;
        }
        const QJsonObject cfg = m_info["config"].toObject();
        const bool on = cfg["sync"].toBool();
        m_folder->setText(cfg["kind"].toString() == "git" ? i18n("Git: %1", cfg["url"].toString()) : i18n("Folder: %1", tilde(cfg["path"].toString())));
        m_folder->setToolTip(cfg["path"].toString());
        m_syncBox->blockSignals(true);
        m_syncBox->setChecked(on);
        m_syncBox->blockSignals(false);
        m_sync->setVisible(on);
        m_git->setVisible(on);
        m_line->setText(lastBackup());
        m_cli->run({"status"}, this, [this](const QJsonValue &s) {
            m_status = s.toObject();
            for (const QJsonValue &c : m_status["categories"].toArray())
                m_cats[c["id"].toString()] = c;
            fillTree();
            if (!m_tree->topLevelItemCount())
                message(i18n("Karry found no settings to back up on this computer."), true);
        });
        if (on)
            m_cli->run({"sync", "--dry-run"}, this, [this](const QJsonValue &r) {
                const QJsonArray inc = r.toObject()["incoming"].toArray();
                if (!inc.isEmpty())
                    m_line->setText(i18np("%1 change from %2", "%1 changes from %2", inc.size(), inc[0].toObject()["machine"].toString()));
            });
    });
}

void Window::fillTree()
{
    m_loading = true;
    QSet<QString> open;
    for (int i = 0; i < m_tree->topLevelItemCount(); i++)
        if (m_tree->topLevelItem(i)->isExpanded())
            open << m_tree->topLevelItem(i)->data(0, IdRole).toString();
    m_tree->clear();
    QSet<QString> off;
    for (const QJsonValue &x : m_status["exclude"].toArray())
        off << x.toString();
    for (const QJsonValue &cv : m_status["categories"].toArray()) {
        const QJsonObject c = cv.toObject();
        const QString id = c["id"].toString(), name = c["name"].toString();
        const QJsonArray files = c["files"].toArray();
        const bool locked = kLocked.contains(id);
        if (files.isEmpty() && !locked)
            continue;
        auto *it = new QTreeWidgetItem(m_tree);
        it->setData(0, IdRole, id);
        if (locked) {
            it->setText(0, id == "secrets" ? i18n("%1 (never copied)", name) : i18n("%1 (this machine only)", name));
            it->setIcon(0, QIcon::fromTheme("object-locked"));
            it->setFlags(Qt::NoItemFlags);
            continue;
        }
        it->setText(0, name);
        it->setIcon(0, QIcon::fromTheme(c["icon"].toString()));
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
        for (const QJsonValue &fv : files) {
            auto *child = new QTreeWidgetItem(it, {fv["label"].toString()});
            child->setData(0, IdRole, fv["path"].toString());
            child->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
            child->setCheckState(0, off.contains(id) || off.contains(fv["path"].toString()) ? Qt::Unchecked : Qt::Checked);
        }
        it->setExpanded(open.contains(id));
    }
    m_loading = false;
}

void Window::saveSelection()
{
    QJsonArray off;
    for (int i = 0; i < m_tree->topLevelItemCount(); i++) {
        auto *it = m_tree->topLevelItem(i);
        if (it->checkState(0) == Qt::Unchecked && it->childCount()) {
            off << it->data(0, IdRole).toString();
            continue;
        }
        for (int k = 0; k < it->childCount(); k++)
            if (it->child(k)->checkState(0) == Qt::Unchecked)
                off << it->child(k)->data(0, IdRole).toString();
    }
    m_cli->run({"config", "--exclude", QString::fromUtf8(QJsonDocument(off).toJson(QJsonDocument::Compact))}, this, [](const QJsonValue &) {});
}

// Dry run first; Restore or Sync only writes after the person accepts what is listed.
void Window::review(const QStringList &args, const QString &title, const QString &action)
{
    m_cli->run(args + QStringList{"--dry-run"}, this, [=, this](const QJsonValue &v) {
        const QJsonObject r = v.toObject();
        const bool isSync = args.value(0) == "sync";
        QJsonArray wins;
        if (!isSync || Confirm::needed(r)) {
            Confirm d(r, m_cats, title, action, this);
            if (d.exec() != QDialog::Accepted)
                return;
            wins = d.remoteWins();
        }
        QStringList apply = args;
        if (isSync)
            apply << "--remote-wins" << QString::fromUtf8(QJsonDocument(wins).toJson(QJsonDocument::Compact));
        m_cli->run(apply, this, [this](const QJsonValue &a) { applied(a.toObject()); });
    });
}

void Window::restore(const QString &file)
{
    review(file.isEmpty() ? QStringList{"restore"} : QStringList{"restore", file}, i18n("Restore"), i18n("Restore"));
}

void Window::sync()
{
    review({"sync"}, i18n("Sync"), i18n("Sync"));
}

void Window::applied(const QJsonObject &r)
{
    QString text = r["published"].isArray() ? i18n("Synced.") : i18n("Restored.");
    if (r["plan"].toObject()["needs_logout"].toBool())
        text += " " + i18n("Log out and back in to finish.");
    message(text, false, r["snapshot"].toObject()["id"].toString());
    reload();
}

void Window::undoDialog()
{
    m_cli->run({"snapshots"}, this, [this](const QJsonValue &v) {
        QDialog d(this);
        d.setWindowTitle(i18n("Undo older changes"));
        auto *col = new QVBoxLayout(&d);
        col->addWidget(new QLabel(i18n("Karry saves a snapshot before every restore or sync. Pick one to put those files back.")));
        static_cast<QLabel *>(col->itemAt(0)->widget())->setWordWrap(true);
        auto *list = new QListWidget;
        const QJsonArray snaps = v.toArray();
        for (int i = snaps.size() - 1; i >= 0; i--) {
            const QJsonObject s = snaps[i].toObject();
            const QDateTime t = QDateTime::fromString(s["created"].toString().left(19) + "Z", Qt::ISODate);
            auto *it = new QListWidgetItem(i18n("%1 · %2 (%3 files)", QLocale().toString(t.toLocalTime(), QLocale::ShortFormat), s["label"].toString(), s["files"].toArray().size()), list);
            it->setData(IdRole, s["id"].toString());
        }
        list->setCurrentRow(0);
        col->addWidget(list);
        auto *box = new QDialogButtonBox(QDialogButtonBox::Cancel);
        auto *ok = box->addButton(i18n("Undo"), QDialogButtonBox::AcceptRole);
        ok->setEnabled(list->count() > 0);
        connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
        connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        col->addWidget(box);
        d.resize(460, 340);
        if (d.exec() == QDialog::Accepted && list->currentItem())
            m_cli->run({"undo", list->currentItem()->data(IdRole).toString()}, this, [this](const QJsonValue &) {
                message(i18n("Undone. Log out and back in to finish."), false);
                reload();
            });
    });
}

void Window::uninstall()
{
    QDialog d(this);
    d.setWindowTitle(i18n("Uninstall Karry"));
    d.setMinimumWidth(520);
    auto *v = new QVBoxLayout(&d);
    auto *intro = new QLabel(i18n("These Karry files will be removed. Your KDE settings and the sync folder are never touched."));
    intro->setWordWrap(true);
    auto *paths = new QLabel;
    paths->setTextInteractionFlags(Qt::TextSelectableByMouse);
    paths->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    auto *keep = new QCheckBox(i18n("Keep snapshots"));
    keep->setChecked(true);
    auto list = [&] {
        m_cli->run(keep->isChecked() ? QStringList{"uninstall", "--keep-snapshots"} : QStringList{"uninstall"}, &d, [paths, &d](const QJsonValue &a) {
            QStringList l;
            for (const QJsonValue &p : a.toArray())
                l << p.toString();
            paths->setText(l.isEmpty() ? i18n("Nothing to remove.") : l.join('\n'));
            d.adjustSize();
        });
    };
    list();
    connect(keep, &QCheckBox::toggled, &d, list);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *remove = box->addButton(i18n("Uninstall"), QDialogButtonBox::AcceptRole);
    remove->setIcon(QIcon::fromTheme("edit-delete"));
    connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    for (QWidget *w : QList<QWidget *>{intro, paths, keep, box})
        v->addWidget(w);
    if (d.exec() != QDialog::Accepted)
        return;
    QStringList args = {"uninstall", "--yes"};
    if (keep->isChecked())
        args << "--keep-snapshots";
    m_cli->run(args, this, [this](const QJsonValue &) {
        const QString exe = QCoreApplication::applicationFilePath(), appimage = qEnvironmentVariable("APPIMAGE");
        if (exe.startsWith("/usr/")) {
            const QString cmd = "sudo pacman -R karry-git";
            QMessageBox box(QMessageBox::Information, i18n("Karry's data was removed"), i18n("To remove the program itself, run this in a terminal:\n\n%1", cmd), QMessageBox::Close, this);
            auto *copy = box.addButton(i18n("Copy command"), QMessageBox::ActionRole);
            box.exec();
            if (box.clickedButton() == copy)
                QApplication::clipboard()->setText(cmd);
        } else if (!appimage.isEmpty()) {
            if (QMessageBox::question(this, i18n("Karry's data was removed"), i18n("Delete the AppImage too?\n\n%1", appimage)) == QMessageBox::Yes)
                QFile::remove(appimage);
        } else {
            QMessageBox::information(this, i18n("Karry's data was removed"), i18n("You can delete the program normally."));
        }
        QApplication::quit();
    });
}
