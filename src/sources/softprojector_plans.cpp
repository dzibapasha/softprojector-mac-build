// Service programs ("программа служения") through the shared folder.
//
// A preacher prepares the program at home in SoftProjector NEW and saves it with
// "Program > Save to the shared folder...". The file goes to the subfolder "Программы служения"
// of the shared songbook folder (Google Drive), and the cloud app copies it to the church Mac.
// There the program opens the newest one by itself when it starts with an empty program, and
// reloads an opened shared program when it was changed elsewhere (if nothing was changed here).
// A newer program that arrives while another one is open is only announced (status bar and menu),
// so nothing changes under the operator's hands during a service.

#include "../headers/softprojector.hpp"
#include "../headers/songsync.hpp"
#include "../headers/spdirs.hpp"
#include "../headers/remoteserver.hpp"
#include "ui_softprojector.h"

#include <QDate>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTimer>

static const char *kPlansSubfolder = "Программы служения";

static QSettings planSettings()
{
    return QSettings(QStringLiteral("SoftProjector"), QStringLiteral("Plans"));
}

QString SoftProjector::plansFolder(bool create) const
{
    const QString root = SongSync::folder();
    if (root.isEmpty() || !QDir(root).exists())
        return QString();
    const QString dir = QDir(root).filePath(QString::fromUtf8(kPlansSubfolder));
    if (create)
        QDir().mkpath(dir);
    return QDir(dir).exists() ? dir : QString();
}

static bool isInside(const QString &path, const QString &dir)
{
    if (dir.isEmpty() || path.isEmpty())
        return false;
    const QString d = QDir(dir).canonicalPath();
    const QString p = QFileInfo(path).absolutePath();
    const QString pc = QDir(p).canonicalPath();
    return !d.isEmpty() && (pc == d || pc.startsWith(d + QLatin1Char('/')));
}

// A program in the shared folder is written next door and then put in place in one step,
// so that the cloud app never copies a half-written file to the other computers.
void SoftProjector::saveSchedule(bool overWrite)
{
    const QString root = SongSync::folder();
    if (!isInside(schedule_file_path, root))
    {
        saveScheduleFile(overWrite);
        return;
    }
    const QString real = schedule_file_path;
    const QString tmp = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                            .filePath(QStringLiteral("softprojector-plan-%1.spsc").arg(QDateTime::currentMSecsSinceEpoch()));
    QFile::remove(tmp);
    bool fresh = overWrite || !QFile::exists(real);
    if (!fresh && !QFile::copy(real, tmp))
        fresh = true;
    schedule_file_path = tmp;
    saveScheduleFile(fresh);
    schedule_file_path = real;

    const QString part = QFileInfo(real).absolutePath() + QStringLiteral("/.") + QFileInfo(real).fileName() + QStringLiteral(".part");
    QFile::remove(part);
    bool ok = QFile::copy(tmp, part);
    if (ok)
    {
        QFile::remove(real);
        ok = QFile::rename(part, real);
    }
    QFile::remove(tmp);
    QFile::remove(part);
    if (!ok)
    {
        is_schedule_saved = false;
        QMessageBox::warning(this, remoteText(remoteLang(), "Service program", "Программа служения", "Програма служіння"),
            remoteText(remoteLang(), "The program could not be written to the shared folder.",
                       "Не удалось записать программу в общую папку.",
                       "Не вдалося записати програму в спільну теку."));
        return;
    }
    planOpenedTime = QFileInfo(real).lastModified();
    qInfo().noquote() << "PLAN saved to the shared folder:" << QFileInfo(real).fileName();
}

void SoftProjector::openPlanFile(const QString &path)
{
    schedule_file_path = path;
    openSchedule();
    is_schedule_saved = true;
    planOpenedTime = QFileInfo(path).lastModified();
    planNewerPath.clear();
    updateWindowText();
    retranslatePlans();
    qInfo().noquote() << "PLAN opened:" << QFileInfo(path).fileName();
}

void SoftProjector::setupPlans()
{
    plansMenu = ui->menuSchedule;
    plansMenu->addSeparator();
    planSaveSharedAction = plansMenu->addAction(QString());
    planSaveSharedAction->setMenuRole(QAction::NoRole);
    planOpenSharedAction = plansMenu->addAction(QString());
    planOpenSharedAction->setMenuRole(QAction::NoRole);
    planNewerAction = plansMenu->addAction(QString());
    planNewerAction->setMenuRole(QAction::NoRole);
    planNewerAction->setVisible(false);
    planAutoOpenAction = plansMenu->addAction(QString());
    planAutoOpenAction->setMenuRole(QAction::NoRole);
    planAutoOpenAction->setCheckable(true);
    planAutoOpenAction->setChecked(planSettings().value(QStringLiteral("autoOpen"), true).toBool());

    connect(planAutoOpenAction, &QAction::toggled, this, [](bool on) {
        planSettings().setValue(QStringLiteral("autoOpen"), on);
    });

    connect(planSaveSharedAction, &QAction::triggered, this, [this]() {
        const QString lang = remoteLang();
        const QString dir = plansFolder(true);
        if (dir.isEmpty())
        {
            QMessageBox::information(this, planSaveSharedAction->text(),
                remoteText(lang, "First connect the shared folder: menu \"Shared songbooks\" > \"Connect shared folder...\".",
                           "Сначала подключите общую папку: меню «Общие сборники» → «Подключить общую папку…».",
                           "Спочатку підключіть спільну теку: меню «Спільні збірники» → «Підключити спільну теку…»."));
            return;
        }
        // suggested name: the next Sunday (or today, if it is Sunday)
        QDate d = QDate::currentDate();
        while (d.dayOfWeek() != 7)
            d = d.addDays(1);
        const QString suggested = QDir(dir).filePath(remoteText(lang, "Service %1", "Служение %1", "Служіння %1")
                                                     .arg(d.toString(QStringLiteral("yyyy-MM-dd"))) + QStringLiteral(".spsc"));
        QString path = QFileDialog::getSaveFileName(this, planSaveSharedAction->text(), suggested,
                                                    tr("SoftProjector schedule file ") + "(*.spsc)");
        if (path.isEmpty())
            return;
        if (!path.endsWith(QLatin1String(".spsc")))
            path += QStringLiteral(".spsc");
        schedule_file_path = path;
        saveSchedule(true);
        updateWindowText();
        statusBar()->showMessage(remoteText(lang, "Saved to the shared folder; the church computer gets it in a minute or two.",
                                            "Сохранено в общую папку — на церковный компьютер программа придёт через минуту-две.",
                                            "Збережено в спільну теку — на церковний комп'ютер програма прийде за хвилину-дві."), 15000);
    });

    connect(planOpenSharedAction, &QAction::triggered, this, [this]() {
        const QString dir = plansFolder(false);
        if (dir.isEmpty())
        {
            QMessageBox::information(this, planOpenSharedAction->text(),
                remoteText(remoteLang(), "There are no programs in the shared folder yet.",
                           "В общей папке пока нет программ служения.",
                           "У спільній теці поки немає програм служіння."));
            return;
        }
        const QString path = QFileDialog::getOpenFileName(this, planOpenSharedAction->text(), dir,
                                                          tr("SoftProjector schedule file ") + "(*.spsc)");
        if (path.isEmpty())
            return;
        if (!is_schedule_saved && !schedule.isEmpty())
        {
            if (QMessageBox::question(this, planOpenSharedAction->text(),
                    remoteText(remoteLang(), "The current program has unsaved changes. Open the other one anyway?",
                               "В текущей программе есть несохранённые изменения. Всё равно открыть другую?",
                               "У поточній програмі є незбережені зміни. Все одно відкрити іншу?")) != QMessageBox::Yes)
                return;
        }
        openPlanFile(path);
    });

    connect(planNewerAction, &QAction::triggered, this, [this]() {
        if (planNewerPath.isEmpty() || !QFile::exists(planNewerPath))
            return;
        if (!is_schedule_saved && !schedule.isEmpty())
        {
            if (QMessageBox::question(this, planNewerAction->text(),
                    remoteText(remoteLang(), "The current program has unsaved changes. Open the new one anyway?",
                               "В текущей программе есть несохранённые изменения. Всё равно открыть новую?",
                               "У поточній програмі є незбережені зміни. Все одно відкрити нову?")) != QMessageBox::Yes)
                return;
        }
        openPlanFile(planNewerPath);
    });

    planTimer = new QTimer(this);
    planTimer->setInterval(45 * 1000);
    connect(planTimer, &QTimer::timeout, this, [this]() { checkSharedPlans(false); });
    planTimer->start();
    QTimer::singleShot(4000, this, [this]() { checkSharedPlans(true); });
}

void SoftProjector::retranslatePlans()
{
    if (!planSaveSharedAction)
        return;
    const QString lang = remoteLang();
    planSaveSharedAction->setText(remoteText(lang, "Save to the shared folder...", "Сохранить в общую папку...", "Зберегти в спільну теку..."));
    planOpenSharedAction->setText(remoteText(lang, "Open from the shared folder...", "Открыть из общей папки...", "Відкрити зі спільної теки..."));
    planAutoOpenAction->setText(remoteText(lang, "Open the newest program from the shared folder automatically",
                                           "Открывать новую программу из общей папки автоматически",
                                           "Відкривати нову програму зі спільної теки автоматично"));
    planNewerAction->setVisible(!planNewerPath.isEmpty());
    if (!planNewerPath.isEmpty())
        planNewerAction->setText(remoteText(lang, "Open the new program \"%1\"", "Открыть новую программу «%1»", "Відкрити нову програму «%1»")
                                 .arg(QFileInfo(planNewerPath).completeBaseName()));
}

void SoftProjector::checkSharedPlans(bool atStart)
{
    const QString dir = plansFolder(false);
    if (dir.isEmpty())
        return;
    const QString lang = remoteLang();

    // 1. The open program is a shared one and was changed on another computer
    if (isInside(schedule_file_path, dir) && QFile::exists(schedule_file_path) && planOpenedTime.isValid())
    {
        const QDateTime now = QFileInfo(schedule_file_path).lastModified();
        if (now > planOpenedTime)
        {
            if (is_schedule_saved)
            {
                const int row = ui->listWidgetSchedule->currentRow();
                openPlanFile(schedule_file_path);
                if (row >= 0 && row < ui->listWidgetSchedule->count())
                    ui->listWidgetSchedule->setCurrentRow(row);
                statusBar()->showMessage(remoteText(lang, "The service program was changed on another computer and has been updated.",
                                                    "Программу служения изменили на другом компьютере — она обновлена.",
                                                    "Програму служіння змінили на іншому комп'ютері — її оновлено."), 20000);
            }
            else
            {
                planOpenedTime = now; // ask only once
                statusBar()->showMessage(remoteText(lang, "This program was also changed on another computer; your changes here are kept.",
                                                    "Эту программу изменили и на другом компьютере; ваши изменения здесь сохранены.",
                                                    "Цю програму змінили і на іншому комп'ютері; ваші зміни тут збережено."), 20000);
            }
        }
    }

    // 2. A newer program in the folder (prepared at home for the coming service)
    const QFileInfoList files = QDir(dir).entryInfoList(QStringList() << QStringLiteral("*.spsc"), QDir::Files, QDir::Time);
    if (files.isEmpty())
        return;
    const QFileInfo newest = files.first();
    if (newest.lastModified() < QDateTime::currentDateTime().addDays(-14))
        return; // nothing recent
    if (QFileInfo(schedule_file_path).canonicalFilePath() == newest.canonicalFilePath())
        return;
    if (planSettings().value(QStringLiteral("seen")).toString() == newest.fileName() + QLatin1Char('@')
            + newest.lastModified().toString(Qt::ISODate) && !atStart)
        return;

    const bool emptyHere = schedule.isEmpty();
    if (emptyHere && planAutoOpenAction->isChecked())
    {
        openPlanFile(newest.absoluteFilePath());
        statusBar()->showMessage(remoteText(lang, "Opened the service program \"%1\" from the shared folder.",
                                            "Открыта программа служения «%1» из общей папки.",
                                            "Відкрито програму служіння «%1» зі спільної теки.").arg(newest.completeBaseName()), 20000);
    }
    else if (planNewerPath != newest.absoluteFilePath())
    {
        planNewerPath = newest.absoluteFilePath();
        retranslatePlans();
        statusBar()->showMessage(remoteText(lang, "A new service program \"%1\" is in the shared folder: menu \"Schedule\".",
                                            "В общей папке есть новая программа служения «%1»: меню «Программа».",
                                            "У спільній теці є нова програма служіння «%1»: меню «Програма».").arg(newest.completeBaseName()), 30000);
    }
    planSettings().setValue(QStringLiteral("seen"), newest.fileName() + QLatin1Char('@') + newest.lastModified().toString(Qt::ISODate));
}
