// Menu "Общие сборники": the shared songbook folder (see songsync.hpp).
//
// When it runs:
//  - at the start of the program: changes from the folder are taken in, this computer's changes are written;
//  - every 2 minutes and when the program closes: only this computer's changes are written,
//    so the songbooks on the operator's screen never change by themselves during a service;
//    if the folder has news, the menu says so;
//  - "Sync now": everything, and the person decides about conflicts.

#include "../headers/softprojector.hpp"
#include "../headers/songsync.hpp"
#include "../headers/remoteserver.hpp"
#include "../headers/spdirs.hpp"
#include "ui_softprojector.h"

#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTimer>

// Earlier test runs of the build server put a songbook "Test" (one song, "Тестовая песня" No. 7) into the
// shared folder, and from there onto the church computers. Such songbooks are removed; removing them
// here also moves their files out of the shared folder at the next sync.
static int removeBuildTestSongbooks()
{
    QSqlQuery q;
    QStringList ids;
    if (q.exec(QStringLiteral("SELECT b.id FROM Songbooks b WHERE b.name = 'Test' "
                              "AND (SELECT COUNT(*) FROM Songs s WHERE s.songbook_id = b.id) = 1 "
                              "AND EXISTS (SELECT 1 FROM Songs s WHERE s.songbook_id = b.id AND s.number = 7 AND s.title = 'Тестовая песня')")))
        while (q.next())
            ids << q.value(0).toString();
    for (const QString &id : std::as_const(ids))
    {
        QSqlQuery d;
        d.prepare(QStringLiteral("DELETE FROM Songs WHERE songbook_id = ?"));
        d.addBindValue(id);
        d.exec();
        d.prepare(QStringLiteral("DELETE FROM Songbooks WHERE id = ?"));
        d.addBindValue(id);
        d.exec();
    }
    return ids.size();
}

void SoftProjector::setupSync()
{
    if (!qEnvironmentVariableIsSet("SOFTPROJECTOR_REMOTE_TEST_PIN") && removeBuildTestSongbooks() > 0)
        songWidget->updateSongbooks();
    syncMenu = new QMenu(this);
    menuBar()->insertMenu(ui->menuHelp->menuAction(), syncMenu);

    syncInfoAction = syncMenu->addAction(QString());
    syncInfoAction->setEnabled(false);
    syncInfoAction->setMenuRole(QAction::NoRole);
    syncMenu->addSeparator();
    syncNowAction = syncMenu->addAction(QString());
    syncNowAction->setMenuRole(QAction::NoRole);
    syncNowAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
    syncChooseAction = syncMenu->addAction(QString());
    syncChooseAction->setMenuRole(QAction::NoRole);
    syncOffAction = syncMenu->addAction(QString());
    syncOffAction->setMenuRole(QAction::NoRole);

    connect(syncNowAction, &QAction::triggered, this, [this]() {
        if (SongSync::folder().isEmpty())
            chooseSyncFolder();
        else
            runSync(true, true);
    });
    connect(syncChooseAction, &QAction::triggered, this, &SoftProjector::chooseSyncFolder);
    connect(syncOffAction, &QAction::triggered, this, [this]() {
        const QString lang = remoteLang();
        if (QMessageBox::question(this, syncMenu->title(),
                remoteText(lang, "Stop using the shared folder on this computer? Songbooks stay on this computer and in the folder.",
                           "Перестать использовать общую папку на этом компьютере? Сборники останутся и здесь, и в папке.",
                           "Перестати використовувати спільну теку на цьому комп’ютері? Збірники залишаться і тут, і в теці."))
            == QMessageBox::Yes)
        {
            SongSync::setFolder(QString());
            syncPending = 0;
            retranslateSync();
        }
    });

    syncTimer = new QTimer(this);
    syncTimer->setInterval(2 * 60 * 1000);
    connect(syncTimer, &QTimer::timeout, this, [this]() { runSync(false, false); });
    syncTimer->start();
    QTimer::singleShot(8000, this, [this]() { runSync(false, true); });
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this]() { runSync(false, false); });
}

void SoftProjector::retranslateSync()
{
    if (!syncMenu)
        return;
    const QString lang = remoteLang();
    syncMenu->setTitle(remoteText(lang, "Shared songbooks", "Общие сборники", "Спільні збірники"));
    const QString dir = SongSync::folder();
    if (dir.isEmpty())
        syncInfoAction->setText(remoteText(lang, "Shared folder: not set", "Общая папка: не выбрана", "Спільна тека: не вибрана"));
    else
        syncInfoAction->setText(remoteText(lang, "Shared folder: %1", "Общая папка: %1", "Спільна тека: %1")
                                .arg(QDir(dir).dirName()) + (syncLastText.isEmpty() ? QString() : QStringLiteral(" — ") + syncLastText));
    if (syncPending > 0)
        syncNowAction->setText(remoteText(lang, "Sync now (changes in the folder: %1)",
                                          "Синхронизировать сейчас (новое в папке: %1)",
                                          "Синхронізувати зараз (нове в теці: %1)").arg(syncPending));
    else
        syncNowAction->setText(remoteText(lang, "Sync now", "Синхронизировать сейчас", "Синхронізувати зараз"));
    syncChooseAction->setText(dir.isEmpty()
        ? remoteText(lang, "Set up shared folder...", "Подключить общую папку...", "Підключити спільну теку...")
        : remoteText(lang, "Choose another folder...", "Выбрать другую папку...", "Вибрати іншу теку..."));
    syncOffAction->setText(remoteText(lang, "Stop using the shared folder", "Отключить общую папку", "Відключити спільну теку"));
    syncOffAction->setVisible(!dir.isEmpty());
}

void SoftProjector::chooseSyncFolder()
{
    const QString lang = remoteLang();
    QMessageBox info(this);
    info.setIcon(QMessageBox::Information);
    info.setWindowTitle(syncMenu->title());
    info.setText(remoteText(lang, "Songbooks can be kept in one folder that a cloud copies between your computers.",
                            "Сборники можно держать в одной папке, которую облако копирует между вашими компьютерами.",
                            "Збірники можна тримати в одній теці, яку хмара копіює між вашими комп’ютерами."));
    info.setInformativeText(remoteText(lang,
        "1. Install \"Google Drive for desktop\" on every computer and sign in with the same Google account (or share one folder).\n"
        "2. On Google Drive create a folder, for example \"SoftProjector songbooks\".\n"
        "3. Choose that folder in the next window (Google Drive is in the left column of the window).\n\n"
        "Then: a song added or corrected on one computer appears on the others. Changes from the folder are taken in when the program starts and with \"Sync now\"; during a service the songbooks do not change by themselves. A copy of the song database is saved before every change.",
        "1. Установите «Google Диск для компьютера» на каждый компьютер и войдите под одним аккаунтом Google (или откройте общий доступ к одной папке).\n"
        "2. На Google Диске создайте папку, например «SoftProjector сборники».\n"
        "3. Выберите эту папку в следующем окне (Google Диск — в левой колонке окна).\n\n"
        "Дальше: песня, добавленная или исправленная на одном компьютере, появится на других. Изменения из папки принимаются при запуске программы и по команде «Синхронизировать сейчас» — во время служения сборники сами не меняются. Перед каждым изменением сохраняется копия базы песен.",
        "1. Встановіть «Google Диск для комп’ютера» на кожен комп’ютер і увійдіть з одним акаунтом Google (або надайте спільний доступ до однієї теки).\n"
        "2. На Google Диску створіть теку, наприклад «SoftProjector збірники».\n"
        "3. Виберіть цю теку в наступному вікні (Google Диск — у лівій колонці вікна).\n\n"
        "Далі: пісня, додана чи виправлена на одному комп’ютері, з’явиться на інших. Зміни з теки приймаються під час запуску програми та командою «Синхронізувати зараз» — під час служіння збірники самі не змінюються. Перед кожною зміною зберігається копія бази пісень."));
    info.setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
    if (info.exec() != QMessageBox::Ok)
        return;

    QString start = QDir::homePath() + QStringLiteral("/Library/CloudStorage");
    if (!QDir(start).exists())
        start = spLastDir();
    const QString dir = QFileDialog::getExistingDirectory(this,
        remoteText(lang, "Shared songbook folder", "Общая папка для сборников", "Спільна тека для збірників"), start);
    if (dir.isEmpty())
        return;
    SongSync::setFolder(dir);
    retranslateSync();
    runSync(true, true);
}

void SoftProjector::runSync(bool interactive, bool applyIncoming)
{
    if (syncBusy || SongSync::folder().isEmpty())
        return;
    syncBusy = true;
    const QString lang = remoteLang();

    SongSync::Resolver resolver;
    if (interactive)
    {
        resolver = [this, lang](const QString &title, bool firstLink) {
            QMessageBox box(this);
            box.setIcon(QMessageBox::Question);
            box.setWindowTitle(syncMenu->title());
            box.setText(firstLink
                ? remoteText(lang, "The shared folder already has the songbook \"%1\", and it differs from the one on this computer.",
                             "В общей папке уже есть сборник «%1», и он отличается от сборника на этом компьютере.",
                             "У спільній теці вже є збірник «%1», і він відрізняється від збірника на цьому комп’ютері.").arg(title)
                : remoteText(lang, "The songbook \"%1\" was changed both on this computer and on another one.",
                             "Сборник «%1» изменили и на этом компьютере, и на другом.",
                             "Збірник «%1» змінили і на цьому комп’ютері, і на іншому.").arg(title));
            box.setInformativeText(remoteText(lang, "Which version should stay?", "Какую версию оставить?", "Яку версію залишити?"));
            QPushButton *shared = box.addButton(remoteText(lang, "From the folder", "Из общей папки", "Зі спільної теки"), QMessageBox::AcceptRole);
            QPushButton *mine = box.addButton(remoteText(lang, "This computer's", "С этого компьютера", "З цього комп’ютера"), QMessageBox::AcceptRole);
            QPushButton *both = box.addButton(remoteText(lang, "Keep both", "Оставить обе", "Залишити обидві"), QMessageBox::AcceptRole);
            box.addButton(remoteText(lang, "Decide later", "Решить позже", "Вирішити пізніше"), QMessageBox::RejectRole);
            box.setDefaultButton(both);
            box.exec();
            if (box.clickedButton() == shared)
                return SongSync::TakeShared;
            if (box.clickedButton() == mine)
                return SongSync::KeepMine;
            if (box.clickedButton() == both)
                return SongSync::KeepBoth;
            return SongSync::Skip;
        };
    }

    if (interactive)
        QApplication::setOverrideCursor(Qt::WaitCursor);
    SongSync sync;
    const SongSync::Result r = sync.sync(applyIncoming, resolver);
    if (interactive)
        QApplication::restoreOverrideCursor();
    syncBusy = false;

    for (const QString &line : r.log)
        qInfo().noquote() << "sync:" << line;

    if (!r.ok)
    {
        syncLastText = remoteText(lang, "folder not found", "папка не найдена", "теку не знайдено");
        retranslateSync();
        if (interactive)
            QMessageBox::warning(this, syncMenu->title(),
                remoteText(lang, "The shared folder was not found. Is Google Drive (or the other cloud app) running? You can choose the folder again in the menu.",
                           "Общая папка не найдена. Запущен ли Google Диск (или другое облако)? Папку можно выбрать заново в меню.",
                           "Спільну теку не знайдено. Чи запущено Google Диск (або іншу хмару)? Теку можна вибрати знову в меню."));
        return;
    }

    if (r.changedLocal)
        songWidget->updateSongbooks();     // the operator's songbook list shows the new songs

    syncPending = r.pending + r.conflicts;   // conflicts wait for "Sync now", where a person decides
    syncLastText = remoteText(lang, "synced %1", "синхронизировано в %1", "синхронізовано о %1")
                   .arg(QTime::currentTime().toString(QStringLiteral("HH:mm")));
    retranslateSync();

    if (r.pending > 0 && !interactive)
        statusBar()->showMessage(remoteText(lang, "There are changes in the shared songbook folder: menu \"Shared songbooks\" > \"Sync now\".",
                                            "В общей папке есть новые изменения сборников: меню «Общие сборники» > «Синхронизировать сейчас».",
                                            "У спільній теці є нові зміни збірників: меню «Спільні збірники» > «Синхронізувати зараз»."), 20000);

    if (interactive)
    {
        QString text;
        if (r.uploaded + r.updated + r.added == 0 && r.conflicts == 0)
            text = remoteText(lang, "Everything is up to date.", "Всё уже совпадает.", "Усе вже збігається.");
        else
            text = remoteText(lang, "Written to the folder: %1\nUpdated here: %2\nNew here: %3",
                              "Отправлено в папку: %1\nОбновлено здесь: %2\nНовых здесь: %3",
                              "Надіслано в теку: %1\nОновлено тут: %2\nНових тут: %3")
                   .arg(r.uploaded).arg(r.updated).arg(r.added);
        if (r.conflicts > 0)
            text += QStringLiteral("\n") + remoteText(lang, "Left for later: %1", "Отложено: %1", "Відкладено: %1").arg(r.conflicts);
        QMessageBox::information(this, syncMenu->title(), text);
    }
}
