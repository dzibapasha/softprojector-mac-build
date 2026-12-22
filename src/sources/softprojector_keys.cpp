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
    auto addKey = [this](QKeySequence key, std::function<void()> f) {
        QShortcut *s = new QShortcut(key, this);
        s->setContext(Qt::WindowShortcut);
        connect(s, &QShortcut::activated, this, f);
    };

    addKey(QKeySequence(Qt::CTRL | Qt::Key_1), [this]() {
        ui->projectTab->setCurrentWidget(bibleWidget);
        bibleWidget->setBibleBookActive();
    });
    addKey(QKeySequence(Qt::CTRL | Qt::Key_2), [this]() {
        ui->projectTab->setCurrentWidget(songWidget);
        songWidget->setSearchActive();
    });
    addKey(QKeySequence(Qt::CTRL | Qt::Key_3), [this]() { ui->projectTab->setCurrentWidget(pictureWidget); });
    addKey(QKeySequence(Qt::CTRL | Qt::Key_4), [this]() { ui->projectTab->setCurrentWidget(mediaPlayer); });
    addKey(QKeySequence(Qt::CTRL | Qt::Key_5), [this]() { ui->projectTab->setCurrentWidget(announceWidget); });
    addKey(QKeySequence(Qt::CTRL | Qt::Key_F), [this]() {
        if (ui->projectTab->currentWidget() == songWidget)
            songWidget->setSearchActive();
        else
        {
            ui->projectTab->setCurrentWidget(bibleWidget);
            bibleWidget->setBibleSearchActive();
        }
    });
    // "Go live": the button of the open tab that answers to F5
    auto goLive = [this]() {
        QWidget *tab = ui->projectTab->currentWidget();
        if (!tab)
            return;
        const QList<QPushButton *> buttons = tab->findChildren<QPushButton *>();
        for (QPushButton *b : buttons)
        {
            if (b->shortcut() == QKeySequence(Qt::Key_F5) && b->isEnabled() && b->isVisible())
            {
                b->click();
                return;
            }
        }
    };
    addKey(QKeySequence(Qt::CTRL | Qt::Key_Return), goLive);
    addKey(QKeySequence(Qt::CTRL | Qt::Key_Enter), goLive);

    // View menu: text size of the operator's lists
    ui->menuSongs->addSeparator();
    biggerTextAction = ui->menuSongs->addAction(QString());
    biggerTextAction->setShortcuts({ QKeySequence(Qt::CTRL | Qt::Key_Equal), QKeySequence(Qt::CTRL | Qt::Key_Plus) });
    biggerTextAction->setMenuRole(QAction::NoRole);
    connect(biggerTextAction, &QAction::triggered, this, [this]() { setOperatorTextSize((operatorTextSize ? operatorTextSize : operatorNormalSize()) + 2); });
    smallerTextAction = ui->menuSongs->addAction(QString());
    smallerTextAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Minus));
    smallerTextAction->setMenuRole(QAction::NoRole);
    connect(smallerTextAction, &QAction::triggered, this, [this]() { setOperatorTextSize((operatorTextSize ? operatorTextSize : operatorNormalSize()) - 2); });
    normalTextAction = ui->menuSongs->addAction(QString());
    normalTextAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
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

    const QString keysHint = remoteText(lang, "%1 (or fn+%2)", "%1 (или fn+%2)", "%1 (або fn+%2)");
    const struct { QWidget *w; const char *cmd; const char *f; } tabs[] = {
        { bibleWidget, "⌘1", "F6" }, { songWidget, "⌘2", "F7" }, { pictureWidget, "⌘3", nullptr },
        { mediaPlayer, "⌘4", nullptr }, { announceWidget, "⌘5", "F8" } };
    for (const auto &t : tabs)
    {
        const int i = ui->projectTab->indexOf(t.w);
        if (i < 0)
            continue;
        ui->projectTab->setTabToolTip(i, t.f ? keysHint.arg(QString::fromUtf8(t.cmd), QString::fromLatin1(t.f))
                                             : QString::fromUtf8(t.cmd));
    }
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
