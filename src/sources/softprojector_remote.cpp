/***************************************************************************
//
//  SoftProjector - an open source media projection software
//  Web remote support for the main window.
//
//  The functions below are the only way the web remote touches the program.
//  They call the very same functions the mouse and keyboard use (showing a
//  song, next/previous slide, show/clear, schedule), so the operator sees on
//  the computer exactly what the leader does on the tablet.
//
***************************************************************************/

#include "../headers/softprojector.hpp"
#include "../headers/remoteserver.hpp"
#include "ui_softprojector.h"

#include <QAction>
#include <QDir>
#include <QFileDialog>
#include <QMessageBox>
#include <QShortcut>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QSqlQuery>
#include <QStatusBar>

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------

static QString songbookNameById(const QString &songbookId)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT name FROM Songbooks WHERE id = ?"));
    q.addBindValue(songbookId);
    if (q.exec() && q.next())
        return q.value(0).toString();
    return QString();
}

// A song as the tablet needs it: header data and the list of verses.
static QJsonObject songToJson(Song song)
{
    QJsonObject o;
    o.insert(QStringLiteral("ok"), true);
    o.insert(QStringLiteral("id"), song.songID);
    o.insert(QStringLiteral("number"), song.number);
    o.insert(QStringLiteral("book"), song.songbook_name);
    o.insert(QStringLiteral("title"), song.title);
    o.insert(QStringLiteral("notes"), song.notes);

    QJsonArray verses;
    const QStringList blocks = song.getSongTextList();
    for (const QString &block : blocks)
    {
        QStringList lines = block.split(QLatin1Char('\n'));
        QString label;
        if (!lines.isEmpty() && isStanzaTitle(lines.first()))
            label = lines.takeFirst().trimmed();

        QJsonObject v;
        v.insert(QStringLiteral("label"), label);
        v.insert(QStringLiteral("text"), lines.join(QLatin1Char('\n')).trimmed());
        verses.append(v);
    }
    o.insert(QStringLiteral("verses"), verses);
    return o;
}

static bool songLooksValid(const Song &song)
{
    return !(song.title.isEmpty() && song.songText.isEmpty());
}

// ---------------------------------------------------------------------------
// what is on the screen
// ---------------------------------------------------------------------------

QJsonObject SoftProjector::remoteState()
{
    QJsonObject state;
    state.insert(QStringLiteral("showing"), showing);

    const int count = ui->listShow->count();
    QString type = QStringLiteral("none");
    if (pType == VIDEO)
    {
        if (showing)
            type = QStringLiteral("video");
    }
    else if (count > 0)
    {
        switch (pType)
        {
        case SONG:
            type = QStringLiteral("song");
            break;
        case BIBLE:
            type = QStringLiteral("bible");
            break;
        case ANNOUCEMENT:
            type = QStringLiteral("announce");
            break;
        case PICTURE:
            type = QStringLiteral("picture");
            break;
        default:
            break;
        }
    }

    const bool hasList = (type != QLatin1String("none") && type != QLatin1String("video"));

    QJsonObject live;
    live.insert(QStringLiteral("type"), type);
    live.insert(QStringLiteral("title"), type == QLatin1String("none") ? QString() : ui->labelShow->text());
    live.insert(QStringLiteral("songId"), type == QLatin1String("song") ? current_song.songID : 0);
    live.insert(QStringLiteral("count"), hasList ? count : 0);
    live.insert(QStringLiteral("current"), hasList ? ui->listShow->currentRow() : -1);
    // The "Show" button of the program is disabled exactly while text is visible on the projector.
    live.insert(QStringLiteral("visible"),
                showing && type != QLatin1String("none") && !ui->actionShow->isEnabled());

    // For the Bible: the numbers of the verses that are on the screen right now.
    QJsonArray sel;
    if (type == QLatin1String("bible"))
    {
        for (int i = 0; i < count; ++i)
        {
            if (!ui->listShow->item(i)->isSelected())
                continue;
            const QString t = ui->listShow->item(i)->text();
            sel.append(t.left(t.indexOf(QLatin1Char('.'))).toInt());
        }
    }
    live.insert(QStringLiteral("sel"), sel);
    state.insert(QStringLiteral("live"), live);

    QJsonArray plan;
    for (int i = 0; i < schedule.size(); ++i)
    {
        const Schedule &s = schedule.at(i);
        QJsonObject p;
        p.insert(QStringLiteral("type"), s.stype);
        if (s.stype == QLatin1String("song"))
        {
            p.insert(QStringLiteral("name"), s.song.title);
            p.insert(QStringLiteral("number"), s.song.number);
            p.insert(QStringLiteral("book"), s.song.songbook_name);
            p.insert(QStringLiteral("songId"), s.song.songID);
        }
        else
        {
            p.insert(QStringLiteral("name"), s.name);
        }
        plan.append(p);
    }
    state.insert(QStringLiteral("plan"), plan);
    state.insert(QStringLiteral("planCurrent"), ui->listWidgetSchedule->currentRow());
    return state;
}

QJsonObject SoftProjector::remoteSongJsonById(int songId)
{
    if (songId <= 0)
        return QJsonObject();

    SongDatabase db;
    Song song = db.getSong(songId);
    if (!songLooksValid(song))
        return QJsonObject();

    song.songbook_name = songbookNameById(song.songbook_id);
    return songToJson(song);
}

QJsonObject SoftProjector::remoteSongJsonFromPlan(int index)
{
    if (index < 0 || index >= schedule.size())
        return QJsonObject();
    if (schedule.at(index).stype != QLatin1String("song"))
        return QJsonObject();
    return songToJson(schedule.at(index).song);
}

// ---------------------------------------------------------------------------
// commands
// ---------------------------------------------------------------------------

void SoftProjector::remoteGoToSlide(int index)
{
    if (index < 0 || index >= ui->listShow->count())
        return;

    if (ui->rbMultiVerse->isChecked())
        ui->rbMultiVerse->setChecked(false);

    showing = true;
    if (ui->listShow->currentRow() == index)
        updateScreen();                    // same row: nothing would change by itself
    else
        ui->listShow->setCurrentRow(index); // this triggers updateScreen()
}

bool SoftProjector::remoteShowSong(Song song, int verse)
{
    const int verseCount = song.getSongTextList().count();
    if (verseCount == 0)
        return false;
    if (verse < 0)
        verse = 0;
    if (verse >= verseCount)
        verse = verseCount - 1;

    const bool alreadyLive = (pType == SONG && ui->listShow->count() > 0
                              && song.songID > 0 && current_song.songID == song.songID);
    if (alreadyLive)
    {
        // The song is already on the screen: just jump to the verse.
        remoteGoToSlide(verse);
    }
    else
    {
        // The same path as double-clicking a verse in the song tab.
        songWidget->sendToProjector(song, verse);
    }
    return true;
}

bool SoftProjector::remoteShowSongById(int songId, int verse)
{
    if (songId <= 0)
        return false;

    SongDatabase db;
    Song song = db.getSong(songId);
    if (!songLooksValid(song))
        return false;

    song.songbook_name = songbookNameById(song.songbook_id);
    return remoteShowSong(song, verse);
}

bool SoftProjector::remoteShowPlanSong(int index, int verse)
{
    if (index < 0 || index >= schedule.size())
        return false;
    if (schedule.at(index).stype != QLatin1String("song"))
        return false;

    ui->listWidgetSchedule->setCurrentRow(index);
    return remoteShowSong(schedule.at(index).song, verse);
}

bool SoftProjector::remoteScheduleAddSong(int songId)
{
    if (songId <= 0)
        return false;

    SongDatabase db;
    Song song = db.getSong(songId);
    if (!songLooksValid(song))
        return false;

    song.songbook_name = songbookNameById(song.songbook_id);
    addToShcedule(song);
    return true;
}

bool SoftProjector::remoteScheduleGo(int index)
{
    if (index < 0 || index >= schedule.size())
        return false;

    // Videos stay with the operator.
    const QString t = schedule.at(index).stype;
    if (t != QLatin1String("song") && t != QLatin1String("bible") && t != QLatin1String("announce")
            && t != QLatin1String("slideshow"))
        return false;

    ui->listWidgetSchedule->setCurrentRow(index);
    on_listWidgetSchedule_doubleClicked(ui->listWidgetSchedule->model()->index(index, 0));
    return true;
}

QJsonObject SoftProjector::remoteBibleBooks()
{
    return bibleWidget->remoteBooksJson();
}

QJsonObject SoftProjector::remoteBibleChapter(const QString &book, int chapter)
{
    return bibleWidget->remoteChapterJson(book, chapter);
}

QJsonObject SoftProjector::remoteBibleSearch(const QString &query)
{
    return bibleWidget->remoteSearchJson(query);
}

bool SoftProjector::remoteShowBible(const QString &book, int chapter, int firstVerse, int lastVerse)
{
    if (!bibleWidget->remoteSelect(book, chapter, firstVerse, lastVerse))
        return false;
    bibleWidget->sendToProjector(true); // history + goLive, the same as a double click
    return true;
}

bool SoftProjector::remoteScheduleAddBible(const QString &book, int chapter, int firstVerse, int lastVerse)
{
    if (!bibleWidget->remoteSelect(book, chapter, firstVerse, lastVerse))
        return false;
    BibleHistory verse = bibleWidget->getCurrentVerse();
    addToShcedule(verse);
    return true;
}

QJsonObject SoftProjector::remoteSlideShows()
{
    QJsonObject o;
    o.insert(QStringLiteral("ok"), true);
    QJsonArray list;

    QSqlQuery q;
    if (q.exec(QStringLiteral("SELECT s.id, s.name, (SELECT COUNT(*) FROM Slides WHERE ss_id = s.id) "
                              "FROM SlideShows s ORDER BY s.id")))
    {
        while (q.next())
        {
            QJsonObject item;
            item.insert(QStringLiteral("id"), q.value(0).toInt());
            item.insert(QStringLiteral("name"), q.value(1).toString());
            item.insert(QStringLiteral("count"), q.value(2).toInt());
            list.append(item);
        }
    }
    o.insert(QStringLiteral("slideshows"), list);
    return o;
}

QByteArray SoftProjector::remoteSlideThumb(int showId, int index)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT pix_prev FROM Slides WHERE ss_id = ? AND p_order = ?"));
    q.addBindValue(showId);
    q.addBindValue(index);
    if (q.exec() && q.next())
        return q.value(0).toByteArray();
    return QByteArray();
}

bool SoftProjector::remoteShowSlideShow(int showId, int index)
{
    if (showId <= 0)
        return false;

    // loadSlideShow() does not check that the slide show exists, so check here.
    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM Slides WHERE ss_id = ?"));
    q.addBindValue(showId);
    if (!q.exec() || !q.next() || q.value(0).toInt() <= 0)
        return false;

    SlideShow show;
    show.loadSlideShow(showId);
    if (show.slides.isEmpty())
        return false;

    if (index < 0)
        index = 0;
    if (index >= show.slides.size())
        index = show.slides.size() - 1;

    pictureWidget->sendToPreviewFromSchedule(show); // the operator sees the slide show in the Pictures tab
    setPictureList(show.slides, index, show.name);
    return true;
}

bool SoftProjector::remoteGoto(int index)
{
    if (ui->listShow->count() == 0 || pType == VIDEO)
        return false;
    if (index < 0 || index >= ui->listShow->count())
        return false;
    remoteGoToSlide(index);
    return true;
}

void SoftProjector::remoteNext()
{
    if (ui->listShow->count() == 0 || pType == VIDEO)
        return;

    const int before = ui->listShow->currentRow();
    showing = true; // a command from the tablet always brings the text back
    nextSlide();
    if (ui->listShow->currentRow() == before)
        updateScreen(); // last slide: the row did not change, so refresh by hand
}

void SoftProjector::remotePrev()
{
    if (ui->listShow->count() == 0 || pType == VIDEO)
        return;

    const int before = ui->listShow->currentRow();
    showing = true;
    prevSlide();
    if (ui->listShow->currentRow() == before)
        updateScreen();
}

void SoftProjector::remoteShow()
{
    if (ui->listShow->count() == 0 || pType == VIDEO)
        return;
    on_actionShow_triggered();
}

void SoftProjector::remoteClear()
{
    if (!showing || ui->listShow->count() == 0)
        return;

    if (pType == BIBLE || pType == SONG || pType == ANNOUCEMENT)
        on_actionClear_triggered();   // removes the text, the background stays
    else if (pType == PICTURE)
        on_actionHide_triggered();    // pictures have no "text", so show the idle screen
}

// ---------------------------------------------------------------------------
// menu, status bar and language
// ---------------------------------------------------------------------------

QString SoftProjector::remoteLang() const
{
    const QString l = cur_locale.toLower();
    if (l.startsWith(QLatin1String("ru")))
        return QStringLiteral("ru");
    if (l.startsWith(QLatin1String("ua")) || l.startsWith(QLatin1String("uk")))
        return QStringLiteral("ua");
    return QStringLiteral("en");
}

void SoftProjector::setupRemote()
{
    remoteServer = new RemoteServer(this, this); // owned by the main window

    remoteMenu = new QMenu(this);
    menuBar()->insertMenu(ui->menuHelp->menuAction(), remoteMenu);

    remoteSettingsAction = remoteMenu->addAction(QString());
    remoteSettingsAction->setMenuRole(QAction::NoRole);
    connect(remoteSettingsAction, &QAction::triggered, this, [this]() {
        RemoteDialog dialog(remoteServer, remoteLang(), this);
        dialog.exec();
        updateRemoteStatus();
    });

    remoteLockAction = remoteMenu->addAction(QString());
    remoteLockAction->setMenuRole(QAction::NoRole);
    remoteLockAction->setCheckable(true);
    remoteLockAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L));
    connect(remoteLockAction, &QAction::toggled, this, [this](bool on) {
        remoteServer->setLocked(on);
        updateRemoteStatus();
    });

    // The status bar is only shown while the web remote is switched on.
    remoteStatusLabel = new QLabel(this);
    statusBar()->addPermanentWidget(remoteStatusLabel);
    statusBar()->setVisible(false);

    connect(remoteServer, &RemoteServer::statusChanged, this, &SoftProjector::updateRemoteStatus);
    connect(remoteServer, &RemoteServer::remoteAction, this, [this](const QString &text) {
        statusBar()->showMessage(text, 5000);
    });

    setupPresentations();
    retranslateRemote();
}

void SoftProjector::setupPresentations()
{
    presentationMenu = new QMenu(this);
    menuBar()->insertMenu(ui->menuHelp->menuAction(), presentationMenu);

    presentationImportAction = presentationMenu->addAction(QString());
    presentationImportAction->setMenuRole(QAction::NoRole);
    connect(presentationImportAction, &QAction::triggered, this, [this]() {
        const QString lang = remoteLang();
        const QString title = remoteText(lang, "Import a presentation", "Импорт презентации", "Імпорт презентації");
        const QString filter = remoteText(lang, "Presentations (*.pptx *.ppt *.ppsx *.pps *.odp *.pdf)",
                                          "Презентации (*.pptx *.ppt *.ppsx *.pps *.odp *.pdf)",
                                          "Презентації (*.pptx *.ppt *.ppsx *.pps *.odp *.pdf)");
        const QString file = QFileDialog::getOpenFileName(this, title, QDir::homePath() + QStringLiteral("/Downloads"), filter);
        if (file.isEmpty())
            return;

        QString error;
        if (pictureWidget->importPresentation(file, &error, lang))
        {
            ui->projectTab->setCurrentWidget(pictureWidget);
            QMessageBox::information(this, title,
                remoteText(lang, "Done: %1 slides. The presentation is selected in the Pictures tab; double-click a slide to show it.",
                           "Готово: слайдов %1. Презентация выбрана на вкладке «Изображения»; двойной щелчок по слайду выводит его на экран.",
                           "Готово: слайдів %1. Презентацію вибрано на вкладці «Зображення»; подвійний клік по слайду виводить його на екран.")
                .arg(pictureWidget->lastImportedSlides));
        }
        else if (!error.isEmpty())
        {
            QMessageBox::warning(this, title, error);
        }
    });

    // Deleting a presentation: from this menu, from the right-click menu of the list,
    // or with the Delete key in the list. The program asks for confirmation first.
    presentationDeleteAction = presentationMenu->addAction(QString());
    presentationDeleteAction->setMenuRole(QAction::NoRole);
    connect(presentationDeleteAction, &QAction::triggered, this, [this]() {
        ui->projectTab->setCurrentWidget(pictureWidget);
        if (!pictureWidget->isSlideShowSelected())
        {
            const QString lang = remoteLang();
            QMessageBox::information(this, presentationMenu->title(),
                remoteText(lang, "Select a presentation in the list on the left of the Pictures tab, then delete it.",
                           "Выберите презентацию в списке слева на вкладке «Изображения», затем удалите её.",
                           "Виберіть презентацію у списку ліворуч на вкладці «Зображення», потім видаліть її."));
            return;
        }
        deleteSlideShow();
    });

    QWidget *list = pictureWidget->slideShowList();
    list->setContextMenuPolicy(Qt::ActionsContextMenu);
    list->addAction(presentationImportAction);
    list->addAction(presentationDeleteAction);
    for (const QKeySequence &key : { QKeySequence(Qt::Key_Delete), QKeySequence(Qt::Key_Backspace) })
    {
        QShortcut *sc = new QShortcut(key, list);
        sc->setContext(Qt::WidgetShortcut);
        connect(sc, &QShortcut::activated, presentationDeleteAction, &QAction::trigger);
    }
}

void SoftProjector::retranslatePresentations()
{
    if (!presentationMenu)
        return;
    const QString lang = remoteLang();
    presentationMenu->setTitle(remoteText(lang, "Presentations", "Презентации", "Презентації"));
    presentationDeleteAction->setText(remoteText(lang, "Delete selected presentation...",
                                                 "Удалить выбранную презентацию...",
                                                 "Видалити вибрану презентацію..."));
    presentationImportAction->setText(remoteText(lang, "Import PowerPoint or PDF...",
                                                 "Импорт PowerPoint или PDF...",
                                                 "Імпорт PowerPoint або PDF..."));
}

void SoftProjector::retranslateRemote()
{
    if (!remoteMenu)
        return; // called before the remote was created

    const QString lang = remoteLang();
    retranslatePresentations();
    remoteMenu->setTitle(remoteText(lang, "Web remote", "Веб-пульт", "Веб-пульт"));
    remoteSettingsAction->setText(remoteText(lang, "Web remote settings...",
                                             "Настройки веб-пульта...",
                                             "Налаштування веб-пульта..."));
    remoteLockAction->setText(remoteText(lang, "Lock tablets (view only)",
                                         "Заблокировать планшеты (только просмотр)",
                                         "Заблокувати планшети (лише перегляд)"));
    updateRemoteStatus();
}

void SoftProjector::updateRemoteStatus()
{
    if (!remoteServer || !remoteStatusLabel)
        return;

    const QString lang = remoteLang();
    const bool enabled = remoteServer->isEnabled();
    remoteLockAction->setEnabled(enabled);
    statusBar()->setVisible(enabled);
    if (!enabled)
    {
        remoteStatusLabel->clear();
        return;
    }

    QString text;
    bool warn = false;
    if (!remoteServer->isRunning())
    {
        text = remoteText(lang, "Web remote: cannot start (is port %1 in use?)",
                          "Веб-пульт: не запустился (порт %1 занят?)",
                          "Веб-пульт: не запустився (порт %1 зайнятий?)").arg(remoteServer->port());
        warn = true;
    }
    else
    {
        text = remoteText(lang, "Web remote: %1 device(s)",
                          "Веб-пульт: устройств %1",
                          "Веб-пульт: пристроїв %1").arg(remoteServer->activeClients());
        if (remoteServer->isLocked())
        {
            text += remoteText(lang, " - LOCKED (view only)",
                               " - ЗАБЛОКИРОВАН (только просмотр)",
                               " - ЗАБЛОКОВАНО (лише перегляд)");
            warn = true;
        }
    }

    remoteStatusLabel->setText(text);
    remoteStatusLabel->setStyleSheet(warn ? QStringLiteral("color: #b45f00; font-weight: bold;") : QString());
}
