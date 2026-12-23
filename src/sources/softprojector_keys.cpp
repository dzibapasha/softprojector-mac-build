// Keyboard shortcuts that work on a MacBook without holding fn, and the operator's text size.
//
// On a MacBook the top row (F1...F12) controls brightness, sound, "Do not disturb" and so on;
// F5-F9 reach the program only with fn held. So every F-key has a Cmd twin:
//   Cmd+1 Bible, Cmd+2 Songs, Cmd+3 Pictures, Cmd+4 Media, Cmd+5 Announcements,
//   Cmd+F search (Bible or songs), Cmd+Return "Go live" (the F5 button of the open tab).
// View > Bigger text / Smaller text (Cmd+= / Cmd+-, Cmd+0 back to normal) changes the size of the
// verse, song and service lists in the operator's window; the projector screen is not affected.

#include "../headers/softprojector.hpp"
#include "../headers/remoteserver.hpp"
#include "ui_softprojector.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QKeySequence>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QTextEdit>

#include <functional>

static QSettings viewSettings()
{
    return QSettings(QStringLiteral("SoftProjector"), QStringLiteral("View"));
}

void SoftProjector::setupKeys()
{
    // Build 13 added Cmd+1..5, Cmd+F and Cmd+Return here. They were taken out
    // again at the church's request: the program works with its original keys.

    // View menu: text size of the operator's lists
    ui->menuSongs->addSeparator();
    biggerTextAction = ui->menuSongs->addAction(QString());
    biggerTextAction->setMenuRole(QAction::NoRole);
    connect(biggerTextAction, &QAction::triggered, this, [this]() { setOperatorTextSize((operatorTextSize ? operatorTextSize : operatorNormalSize()) + 2); });
    smallerTextAction = ui->menuSongs->addAction(QString());
    smallerTextAction->setMenuRole(QAction::NoRole);
    connect(smallerTextAction, &QAction::triggered, this, [this]() { setOperatorTextSize((operatorTextSize ? operatorTextSize : operatorNormalSize()) - 2); });
    normalTextAction = ui->menuSongs->addAction(QString());
    normalTextAction->setMenuRole(QAction::NoRole);
    connect(normalTextAction, &QAction::triggered, this, [this]() { setOperatorTextSize(0); });

    operatorTextSize = viewSettings().value(QStringLiteral("operatorTextSize"), 0).toInt();
    if (operatorTextSize)
        setOperatorTextSize(operatorTextSize);
}

void SoftProjector::retranslateKeys()
{
    const QString lang = remoteLang();
    if (!biggerTextAction)
        return;
    biggerTextAction->setText(remoteText(lang, "Bigger text in lists", "Крупнее текст в списках", "Більший текст у списках"));
    smallerTextAction->setText(remoteText(lang, "Smaller text in lists", "Мельче текст в списках", "Менший текст у списках"));
    normalTextAction->setText(remoteText(lang, "Normal text size", "Обычный размер текста", "Звичайний розмір тексту"));

    bibleWidget->setSmartSearchLabel(remoteText(lang, "Smart search (all translations)",
                                                "Умный поиск (все переводы)", "Розумний пошук (усі переклади)"));

}

// Every list, text field and text box of the operator's window gets the chosen size;
// 0 = the normal size of the program.
int SoftProjector::operatorNormalSize() const
{
    const int p = QApplication::font().pointSize();
    return p > 0 ? p : 13;
}

void SoftProjector::setOperatorTextSize(int points)
{
    operatorTextSize = points == 0 ? 0 : qBound(10, points, 32);
    const int apply = operatorTextSize ? operatorTextSize : operatorNormalSize();

    const QList<QWidget *> roots = { ui->projectTab, ui->listShow, ui->listWidgetSchedule };
    for (QWidget *root : roots)
    {
        QList<QWidget *> widgets = root->findChildren<QWidget *>();
        widgets << root;
        for (QWidget *w : std::as_const(widgets))
        {
            if (qobject_cast<QAbstractItemView *>(w) || qobject_cast<QLineEdit *>(w) || qobject_cast<QTextEdit *>(w))
            {
                QFont f = w->font();
                f.setPointSize(apply);
                w->setFont(f);
            }
        }
    }
    viewSettings().setValue(QStringLiteral("operatorTextSize"), operatorTextSize);
}
