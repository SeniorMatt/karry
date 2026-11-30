#include "confirm.h"
#include <KLocalizedString>
#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QTreeWidget>
#include <QVBoxLayout>

static QLabel *text(const QString &t, bool bold = false)
{
    auto *l = new QLabel(t);
    l->setWordWrap(true);
    QFont f = l->font();
    f.setBold(bold);
    l->setFont(f);
    return l;
}

static QWidget *warning(const QString &t)
{
    auto *w = new QWidget;
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    auto *i = new QLabel;
    i->setPixmap(QIcon::fromTheme("dialog-warning").pixmap(16, 16));
    h->addWidget(i, 0, Qt::AlignTop);
    h->addWidget(text(t), 1);
    return w;
}

static QString setting(const QJsonObject &c)
{
    return QString("%1 › %2").arg(c["group"].toString().remove('[').remove(']'), c["key"].toString());
}

bool Confirm::needed(const QJsonObject &r)
{
    const QJsonObject plan = r["plan"].toObject();
    return !plan["changes"].toArray().isEmpty() || !r["conflicts"].toArray().isEmpty() || !plan["shortcut_issues"].toArray().isEmpty();
}

Confirm::Confirm(const QJsonObject &r, const QJsonObject &cats, const QString &title, const QString &action, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(title);
    resize(560, 560);
    const QJsonObject plan = r["plan"].toObject();
    auto *page = new QWidget;
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 8, 0);

    auto *tree = new QTreeWidget;
    tree->setHeaderLabels({i18n("Setting"), i18n("Change")});
    tree->setIconSize({16, 16});
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    QMap<QString, QTreeWidgetItem *> catItems, fileItems;
    QStringList hints;
    for (const QJsonValue &cv : plan["changes"].toArray()) {
        const QJsonObject c = cv.toObject();
        const QString type = c["type"].toString(), cat = c["category"].toString(), file = c["store_path"].toString();
        if (type == "InstallHint") {
            hints << c["command"].toString();
            continue;
        }
        if (type == "NeedsLogout")
            continue;
        auto *&ci = catItems[cat];
        if (!ci) {
            ci = new QTreeWidgetItem(tree, {cats[cat].toObject()["name"].toString(cat)});
            ci->setIcon(0, QIcon::fromTheme(cats[cat].toObject()["icon"].toString()));
        }
        const QString name = QFileInfo(file).fileName();
        if (type == "WriteFile") {
            new QTreeWidgetItem(ci, {name, c["existing"].toBool() ? i18n("replace file") : i18n("new file")});
            continue;
        }
        auto *&fi = fileItems[file];
        if (!fi)
            fi = new QTreeWidgetItem(ci, {name});
        const QString change = type == "DeleteKey" ? i18n("%1 → removed", c["old"].toString()) : c["old"].isNull() ? c["value"].toString() : QString("%1 → %2").arg(c["old"].toString(), c["value"].toString());
        auto *k = new QTreeWidgetItem(fi, {setting(c), change});
        k->setToolTip(1, change);
        fi->setText(1, i18np("%1 setting", "%1 settings", fi->childCount()));
    }
    if (tree->topLevelItemCount()) {
        v->addWidget(text(i18n("These will change on this computer:"), true));
        tree->expandAll();
        tree->setFixedHeight(180);
        v->addWidget(tree);
    } else {
        delete tree;
    }

    if (!hints.isEmpty())
        v->addWidget(text(i18n("Install these first. Some themes and plugins come from packages:"), true));
    for (const QString &cmd : hints) {
        auto *row = new QHBoxLayout;
        auto *code = text(cmd);
        code->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        code->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto *copy = new QPushButton(QIcon::fromTheme("edit-copy"), i18n("Copy"));
        connect(copy, &QPushButton::clicked, this, [cmd] { QApplication::clipboard()->setText(cmd); });
        row->addWidget(code, 1);
        row->addWidget(copy);
        v->addLayout(row);
    }
    for (const QJsonValue &i : plan["shortcut_issues"].toArray())
        v->addWidget(warning(i.toObject()["message"].toString()));
    for (const QJsonValue &w : plan["warnings"].toArray())
        v->addWidget(text(w.toString()));
    if (plan["needs_logout"].toBool())
        v->addWidget(text(i18n("Log out and back in to finish."), true));
    const QJsonArray conflicts = r["conflicts"].toArray();
    if (!conflicts.isEmpty())
        v->addWidget(text(i18n("Both computers changed these. Choose which value to keep:"), true));
    for (const QJsonValue &cv : conflicts) {
        const QJsonObject c = cv.toObject();
        const QString mine = c["local"].isNull() ? i18n("(not set)") : c["local"].toString(), other = c["remote"].isNull() ? i18n("(not set)") : c["remote"].toString();
        v->addWidget(text(c["key"].toString().isEmpty() ? QFileInfo(c["store_path"].toString()).fileName() : setting(c)));
        auto *keep = new QRadioButton(i18n("Keep mine: %1", mine)), *use = new QRadioButton(i18n("Use theirs: %1", other));
        keep->setChecked(true);
        auto *g = new QButtonGroup(page);
        g->addButton(keep);
        g->addButton(use);
        v->addWidget(keep);
        v->addWidget(use);
        m_theirs << qMakePair(QString("%1|%2|%3").arg(c["store_path"].toString(), c["group"].toString(), c["key"].toString()), use);
    }

    if (v->count() == 0)
        v->addWidget(text(i18n("Nothing to change on this computer.")));
    v->addStretch(0);

    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(page);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *ok = box->addButton(action, QDialogButtonBox::AcceptRole);
    ok->setDefault(true);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *outer = new QVBoxLayout(this);
    outer->addWidget(scroll, 1);
    outer->addWidget(box);
}

QJsonArray Confirm::remoteWins() const
{
    QJsonArray wins;
    for (const auto &t : m_theirs)
        if (t.second->isChecked())
            wins << t.first;
    return wins;
}
