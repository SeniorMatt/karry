#include "confirm.h"
#include <KLocalizedString>
#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QTimer>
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

// icon (or empty space) on the left, text on the right
static QWidget *row(const QString &icon, QWidget *body)
{
    auto *w = new QWidget;
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    auto *i = new QLabel;
    i->setFixedSize(16, 16);
    if (!icon.isEmpty())
        i->setPixmap(QIcon::fromTheme(icon).pixmap(QSize(16, 16), i->devicePixelRatioF()));
    h->addWidget(i, 0, Qt::AlignTop);
    h->addWidget(body, 1);
    return w;
}

// True when the dialog would show something. Hidden bookkeeping entries (_k_*, logout notes) don't count.
bool Confirm::needed(const QJsonObject &r)
{
    const QJsonObject plan = r["plan"].toObject();
    for (const QJsonValue &cv : plan["changes"].toArray()) {
        const QString type = cv["type"].toString();
        if (type == "InstallHint" || (type != "NeedsLogout" && !cv["key"].toString().startsWith("_k_")))
            return true;
    }
    return !r["conflicts"].toArray().isEmpty() || !plan["shortcut_issues"].toArray().isEmpty() || plan["needs_logout"].toBool();
}

Confirm::Confirm(const QJsonObject &r, const QJsonObject &cats, const QString &title, const QString &action, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(title);
    const QJsonObject plan = r["plan"].toObject();
    auto *page = new QWidget;
    auto *v = new QVBoxLayout(page);
    v->setSpacing(8);

    // Friendly names of apps and actions ("org.kde.dolphin.desktop" -> "Dolphin"), as far as the backup knows them
    QHash<QString, QString> friendly;
    for (const QJsonValue &cv : plan["changes"].toArray())
        if (cv["key"].toString() == "_k_friendly_name")
            friendly[cv["group"].toString().remove('[').remove(']')] = cv["value"].toString();
    auto name = [&](QString g) {
        g.remove('[').remove(']');
        return friendly.value(g, g.endsWith(".desktop") ? g.chopped(8) : g);
    };

    // One line per category; the raw list goes into the details
    QStringList order, details;
    QMap<QString, int> settings, files;
    QMap<QString, QStringList> lines;
    QStringList hints;
    for (const QJsonValue &cv : plan["changes"].toArray()) {
        const QJsonObject c = cv.toObject();
        const QString type = c["type"].toString(), cat = c["category"].toString();
        if (type == "InstallHint") {
            hints << c["command"].toString();
            continue;
        }
        if (type == "NeedsLogout" || c["key"].toString().startsWith("_k_"))
            continue;
        if (!order.contains(cat))
            order << cat;
        if (type == "WriteFile") {
            files[cat]++;
            lines[cat] << QString("%1 (%2)").arg(QFileInfo(c["store_path"].toString()).fileName(), c["existing"].toBool() ? i18n("replace") : i18n("new"));
            continue;
        }
        settings[cat]++;
        const bool shortcut = c["store_path"].toString().endsWith("kglobalshortcutsrc");
        auto val = [&](const QJsonValue &x) { return shortcut ? x.toString().section(',', 0, 0).replace('\t', ", ") : x.toString(); };
        const QString change = type == "DeleteKey" ? i18n("removed") : c["old"].isNull() ? val(c["value"]) : QString("%1 → %2").arg(val(c["old"]), val(c["value"]));
        lines[cat] << QString("%1 › %2: %3").arg(shortcut ? name(c["group"].toString()) : QFileInfo(c["store_path"].toString()).fileName(), c["key"].toString(), change);
    }
    if (!order.isEmpty())
        v->addWidget(text(i18n("This will change on this computer:"), true));
    for (const QString &cat : order) {
        QStringList parts;
        if (settings[cat])
            parts << i18np("%1 setting", "%1 settings", settings[cat]);
        if (files[cat])
            parts << i18n("%1 to copy", files[cat]);
        v->addWidget(row(cats[cat].toObject()["icon"].toString(), text(QString("%1 — %2").arg(cats[cat].toObject()["name"].toString(cat), parts.join(", ")))));
        details << cats[cat].toObject()["name"].toString(cat) + "\n    " + lines[cat].join("\n    ");
    }

    // Shortcut problems in one line, the (de-duplicated) list in the details
    QSet<QString> seen;
    QStringList problems;
    int clashes = 0, missing = 0;
    for (const QJsonValue &iv : plan["shortcut_issues"].toArray()) {
        const QJsonObject i = iv.toObject();
        QString msg = i["message"].toString();
        for (auto it = friendly.cbegin(); it != friendly.cend(); ++it)
            if (it.key().endsWith(".desktop"))
                msg.replace(it.key(), it.value());
        msg.replace(".desktop", "");
        if (seen.contains(msg))
            continue;
        seen << msg;
        problems << msg;
        (i["kind"].toString() == "Duplicate" || i["kind"].toString() == "Shadowed" ? clashes : missing)++;
    }
    if (!problems.isEmpty()) {
        QStringList parts;
        if (clashes)
            parts << i18np("%1 shortcut clash", "%1 shortcuts clash", clashes);
        if (missing)
            parts << i18np("%1 shortcut points to an app that isn't installed", "%1 shortcuts point to apps that aren't installed", missing);
        v->addWidget(row("dialog-warning", text(parts.join(", "))));
        details << i18n("Shortcut problems") + "\n    " + problems.join("\n    ");
    }
    if (!plan["warnings"].toArray().isEmpty()) {
        QStringList w;
        for (const QJsonValue &x : plan["warnings"].toArray())
            w << x.toString();
        details << i18n("Notes") + "\n    " + w.join("\n    ");
    }

    // Things that need an action stay visible
    if (!hints.isEmpty())
        v->addWidget(text(i18n("Install these first. Some themes and plugins come from packages:"), true));
    for (const QString &cmd : hints) {
        auto *h = new QHBoxLayout;
        auto *code = text(cmd);
        code->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        code->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto *copy = new QPushButton(QIcon::fromTheme("edit-copy"), i18n("Copy"));
        connect(copy, &QPushButton::clicked, this, [cmd] { QApplication::clipboard()->setText(cmd); });
        h->addWidget(code, 1);
        h->addWidget(copy);
        v->addLayout(h);
    }
    const QJsonArray conflicts = r["conflicts"].toArray();
    if (!conflicts.isEmpty())
        v->addWidget(text(i18n("Both computers changed these. Which one do you want?"), true));
    for (const QJsonValue &cv : conflicts) {
        const QJsonObject c = cv.toObject();
        const QString mine = c["local"].isNull() ? i18n("(not set)") : c["local"].toString(), other = c["remote"].isNull() ? i18n("(not set)") : c["remote"].toString();
        auto *h = new QHBoxLayout;
        auto *l = new QLabel(c["key"].toString().isEmpty() ? QFileInfo(c["store_path"].toString()).fileName() : QString("%1 › %2").arg(name(c["group"].toString()), c["key"].toString()));
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto *keep = new QPushButton(i18n("Keep mine")), *use = new QPushButton(i18n("Use theirs"));
        keep->setToolTip(mine);
        use->setToolTip(other);
        auto *g = new QButtonGroup(page);
        for (auto *b : {keep, use}) {
            b->setCheckable(true);
            g->addButton(b);
            h->addWidget(b);
        }
        keep->setChecked(true);
        h->insertWidget(0, l, 1);
        v->addLayout(h);
        m_theirs << qMakePair(QString("%1|%2|%3").arg(c["store_path"].toString(), c["group"].toString(), c["key"].toString()), use);
    }
    if (plan["needs_logout"].toBool())
        v->addWidget(row("system-log-out", text(i18n("Log out and back in to finish."))));

    // The list of details, folded away until asked for (a plain text box: a restore can list thousands of lines)
    auto *more = new QPlainTextEdit;
    more->setReadOnly(true);
    more->setLineWrapMode(QPlainTextEdit::NoWrap);
    more->setPlainText(details.join("\n\n"));
    more->hide();
    auto *toggle = new QPushButton(i18n("Show details"));
    toggle->setFlat(true);
    toggle->setVisible(!details.isEmpty());
    v->addWidget(toggle, 0, Qt::AlignLeft);
    v->addWidget(more, 1);

    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(page);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    box->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    box->addButton(action, QDialogButtonBox::AcceptRole)->setDefault(true);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    for (auto *b : page->findChildren<QPushButton *>())
        b->setAutoDefault(false); // only the action button answers Enter
    auto *outer = new QVBoxLayout(this);
    outer->addWidget(scroll, 1);
    outer->addWidget(box);

    // Size to the content, up to a maximum; only then does the one scroll area scroll
    auto fit = [=, this] {
        page->layout()->activate();
        const int em = fontMetrics().height();
        scroll->setMinimumHeight(qMin(page->sizeHint().height(), 28 * em));
        setMinimumWidth(32 * em);
        adjustSize();
    };
    connect(toggle, &QPushButton::clicked, this, [=, this] {
        more->setVisible(!more->isVisible());
        toggle->setText(more->isVisible() ? i18n("Hide details") : i18n("Show details"));
        QTimer::singleShot(0, this, fit);
    });
    fit();
}

QJsonArray Confirm::remoteWins() const
{
    QJsonArray wins;
    for (const auto &t : m_theirs)
        if (t.second->isChecked())
            wins << t.first;
    return wins;
}
