#pragma once
#include "cli.h"
#include <QDateTime>
#include <QJsonObject>
#include <QMainWindow>
#include <QTimer>

class KMessageWidget;
class QAction;
class QCheckBox;
class QLabel;
class QPushButton;
class QToolButton;
class QTreeWidget;

class Window : public QMainWindow
{
    Q_OBJECT
public:
    Window();

private:
    void reload();
    void fillTree();
    void saveSelection();
    void message(const QString &text, bool error, const QString &undoId = {});
    void restore(const QString &file);
    void sync();
    void review(const QStringList &args, const QString &title, const QString &action);
    void applied(const QJsonObject &report);
    void undoDialog();
    void uninstall();
    QString lastBackup() const;

    Cli *m_cli;
    KMessageWidget *m_bar;
    QTimer m_barTimer;
    QAction *m_undo;
    QString m_undoId;
    QTreeWidget *m_tree;
    QLabel *m_line, *m_folder;
    QCheckBox *m_syncBox;
    QPushButton *m_restore, *m_sync, *m_git;
    QToolButton *m_backup;
    QTimer m_saveTimer;
    QJsonObject m_info, m_status, m_cats;
    bool m_loading = false;
};
