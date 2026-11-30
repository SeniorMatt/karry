#pragma once
#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>

class QRadioButton;

// What a restore or sync would change. Accepting it is the only way anything gets written.
class Confirm : public QDialog
{
public:
    Confirm(const QJsonObject &report, const QJsonObject &cats, const QString &title, const QString &action, QWidget *parent);
    static bool needed(const QJsonObject &report);
    QJsonArray remoteWins() const; // conflicts where the user chose the other computer's value

private:
    QList<QPair<QString, QRadioButton *>> m_theirs;
};
