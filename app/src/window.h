#pragma once
#include "cli.h"
#include <QJsonObject>
#include <QMainWindow>
#include <QTimer>
#include <functional>

class KMessageWidget;
class QAction;
class QCheckBox;
class QLabel;
class QPushButton;
class QTreeWidget;

class Window : public QMainWindow
{
    Q_OBJECT
public:
    Window();

    // Where file and text questions are asked. Tests replace these; the defaults open the real dialogs.
    struct Pickers {
        std::function<QString(QWidget *, const QString &dir, const QString &name)> save;
        std::function<QString(QWidget *, const QString &dir)> open;
        std::function<QString(QWidget *, const QString &dir)> folder;
        std::function<QString(QWidget *)> gitUrl;
    } pick;

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    void reload(bool checkIncoming = true);
    void applyInfo();
    void fillTree();
    void flush();
    void finishClosing();
    void saveSelection();
    void updateLine();
    void setBusy(bool busy);
    void message(const QString &text, bool error, const QString &undoId = {});
    void exportFile();
    void import();
    void review(const QStringList &args, const QString &title, const QString &action);
    void applied(const QJsonObject &report);
    void undoDialog();
    void uninstall();
    void enableFolder(bool on);
    QString lastSynced() const;

    Cli *m_cli;
    KMessageWidget *m_bar;
    QTimer m_barTimer, m_saveTimer;
    QAction *m_undo;
    QString m_undoId, m_work, m_last, m_lastDir;
    QTreeWidget *m_tree;
    QLabel *m_line, *m_folder;
    QCheckBox *m_syncBox;
    QWidget *m_folderRow;
    QList<QWidget *> m_controls;
    QPushButton *m_export;
    QJsonObject m_info, m_status, m_cats;
    int m_gen = 0, m_incoming = 0;
    QString m_incomingFrom;
    bool m_loading = false, m_closing = false;
};
