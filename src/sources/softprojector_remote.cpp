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
#include "../headers/knownsongs.hpp"
#include "ui_softprojector.h"

#include <QAction>
#include <QDir>
#include <QVBoxLayout>
#include <QDialogButtonBox>
#include <QDialog>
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
#include <QSettings>
#include <QBuffer>
#include <QRegularExpression>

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
    // the church's list: sung here, the key, the other songbooks
    if (const KnownGroup *g = KnownSongs::instance().find(song.songbook_id, song.number))
    {
        QJsonObject k;
        k.insert(QStringLiteral("key"), g->key);
        k.insert(QStringLiteral("section"), g->section);
        k.insert(QStringLiteral("refs"), KnownSongs::refs(*g));
        o.insert(QStringLiteral("known"), k);
    }
    else if (!KnownSongs::instance().isEmpty())
        o.insert(QStringLiteral("known"), false);
    return o;
}

// A line that only names a part of a song: "3 куплет:", "Припев:", "Chorus 2".
static const QRegularExpression &partNameLine()
{
    static const QRegularExpression re(QStringLiteral(
        "^((\\d{1,2})\\s*[-–.]?\\s*(й|-й|ий)?\\s*)?(куплет|verse|strophe|припев|приспів|chorus|refrain)(\\s*\\d{1,2})?\\s*[:.]?$"),
        QRegularExpression::CaseInsensitiveOption);
    return re;
}

// The song as it is kept (the chorus only once), cut into blocks for editing on the tablet.
static QJsonArray songEditBlocks(const QString &songText)
{
    QJsonArray out;
    QString label;
    QStringList lines;
    auto flush = [&]() {
        const QString text = lines.join(QLatin1Char('\n')).trimmed();
        if (text.isEmpty())
            return;
        const QString bare = label.startsWith(QLatin1Char('&')) ? label.mid(1) : label;
        QString kind = QStringLiteral("verse");
        if (isStanzaRefrainTitle(bare))
            kind = QStringLiteral("chorus");
        else if (!bare.isEmpty() && !isStanzaVerseTitle(bare))
            kind = QStringLiteral("other");
        QJsonObject b;
        b.insert(QStringLiteral("kind"), kind);
        b.insert(QStringLiteral("label"), label);
        b.insert(QStringLiteral("text"), text);
        out.append(b);
    };
    const QStringList all = QString(songText).remove(QLatin1Char('\r')).split(QLatin1Char('\n'));
    for (const QString &line : all)
    {
        if (isStanzaTitle(line.trimmed()))
        {
            flush();
            label = line.trimmed();
            lines.clear();
            continue;
        }
        lines << line;
    }
    flush();
    return out;
}

static QString stanzaWord(const QString &lang, const QString &kind)
{
    if (kind == QLatin1String("chorus"))
        return lang == QLatin1String("en") ? QStringLiteral("Chorus")
             : lang == QLatin1String("ua") ? QStringLiteral("Приспів") : QStringLiteral("Припев");
    if (kind == QLatin1String("other"))
        return lang == QLatin1String("en") ? QStringLiteral("Insert") : QStringLiteral("Вставка");
    return lang == QLatin1String("en") ? QStringLiteral("Verse") : QStringLiteral("Куплет");
}

// Blocks from the tablet's editor back to SoftProjector's song text; verses are numbered again.
static QString songTextFromBlocks(const QJsonArray &blocks, const QString &lang)
{
    static const QRegularExpression urlRe(QStringLiteral("(https?://|www\\.)\\S+"), QRegularExpression::CaseInsensitiveOption);
    QStringList out;
    int verseNo = 0;
    bool chorusDone = false;
    for (const QJsonValue &v : blocks)
    {
        const QJsonObject b = v.toObject();
        QStringList lines;
        const QStringList raw = b.value(QStringLiteral("text")).toString().left(5000).split(QLatin1Char('\n'));
        for (QString l : raw)
        {
            l.remove(QLatin1Char('\r'));
            l.remove(urlRe);
            l = l.trimmed();
            if (!l.isEmpty() && !isStanzaTitle(l) && !partNameLine().match(l).hasMatch())
                lines << l;
        }
        if (lines.isEmpty())
            continue;
        const QString kind = b.value(QStringLiteral("kind")).toString();
        QString label;
        if (kind == QLatin1String("chorus"))
        {
            if (chorusDone)
                continue;            // the program repeats the chorus by itself
            chorusDone = true;
            label = stanzaWord(lang, kind);
        }
        else if (kind == QLatin1String("other"))
        {
            label = b.value(QStringLiteral("label")).toString().simplified();
            if (!isStanzaSlideTitle(label))
                label = stanzaWord(lang, kind);
        }
        else
            label = stanzaWord(lang, QStringLiteral("verse")) + QLatin1Char(' ') + QString::number(++verseNo);
        out << label + QLatin1Char('\n') + lines.join(QLatin1Char('\n'));
    }
    return out.join(QLatin1Char('\n'));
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
    live.insert(QStringLiteral("announceId"), type == QLatin1String("announce") ? currentAnnounce.idNum : 0);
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

    // Versions of the lists on the tablet: when a slide show or an announcement is added or deleted
    // on the computer, the tablet loads its list again (and does not offer what is gone).
    QJsonObject lists;
    lists.insert(QStringLiteral("slides"), pictureWidget->slideShowsSignature());
    {
        QStringList parts;
        QSqlQuery q;
        if (q.exec(QStringLiteral("SELECT id, title FROM Announcements")))
            while (q.next())
                parts << q.value(0).toString() + QLatin1Char(':') + q.value(1).toString();
        lists.insert(QStringLiteral("ann"), QString::number(qHash(parts.join(QLatin1Char('|'))), 36));
    }
    lists.insert(QStringLiteral("known"), KnownSongs::instance().revision() * 100000 + int(KnownSongs::instance().groups().size()));
    state.insert(QStringLiteral("lists"), lists);
    state.insert(QStringLiteral("voice"), remoteVoiceState());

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
    QJsonObject o = songToJson(song);
    o.insert(QStringLiteral("blocks"), songEditBlocks(song.songText));
    return o;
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

bool SoftProjector::remoteSelectSong(int songId, int verse, const QString &who)
{
    if (!remoteFollowAction || !remoteFollowAction->isChecked())
        return true;   // switched off by the operator: nothing to do, not an error
    if (songId <= 0)
        return false;
    const bool sameSong = songWidget->previewSongId() == songId;
    if (!sameSong)
    {
        ui->projectTab->setCurrentWidget(songWidget);
        if (!songWidget->openSong(songId))
            return false;
    }
    if (verse >= 0)
        songWidget->selectPreviewVerse(verse);
    if (!sameSong)
    {
        SongDatabase db;
        const Song song = db.getSong(songId);
        const QString lang = remoteLang();
        QString what = song.title;
        if (song.number > 0)
            what = QStringLiteral("%1 %2 · %3").arg(songbookNameById(song.songbook_id)).arg(song.number).arg(song.title);
        const QString from = (who.isEmpty() || who == QLatin1String("?")) ? remoteText(lang, "Tablet", "Планшет", "Планшет") : who;
        statusBar()->showMessage(QStringLiteral("📱 ") + remoteText(lang, "%1 opened: %2", "%1 открыл(а): %2", "%1 відкрив(ла): %2")
                                     .arg(from, what), 60000);
    }
    return true;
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

// ---------------------------------------------------------------------------
// announcements
// ---------------------------------------------------------------------------

QJsonObject SoftProjector::remoteAnnouncements()
{
    QJsonArray list;
    QSqlQuery q;
    QList<int> ids;
    if (q.exec(QStringLiteral("SELECT id FROM Announcements")))
    {
        while (q.next())
            ids << q.value(0).toInt();
    }
    for (int id : std::as_const(ids))
    {
        Announcement a(id);
        a.readData();
        const QStringList slides = a.getAnnounceList();
        if (a.title.trimmed().isEmpty() && slides.isEmpty())
            continue;
        QJsonObject o;
        o.insert(QStringLiteral("id"), id);
        o.insert(QStringLiteral("title"), a.title.trimmed());
        QJsonArray sl;
        for (const QString &t : slides)
            sl.append(t);
        o.insert(QStringLiteral("slides"), sl);
        list.append(o);
    }
    QJsonObject out;
    out.insert(QStringLiteral("ok"), true);
    out.insert(QStringLiteral("announcements"), list);
    return out;
}

bool SoftProjector::remoteShowAnnouncement(int id, int slide)
{
    if (id <= 0)
        return false;
    Announcement a(id);
    a.readData();
    const int count = a.getAnnounceList().count();
    if (count == 0)
        return false;
    if (slide < 0)
        slide = 0;
    if (slide >= count)
        slide = count - 1;

    if (pType == ANNOUCEMENT && ui->listShow->count() == count && currentAnnounce.idNum == id)
        remoteGoToSlide(slide);       // already on the screen: just move to the slide
    else
        setAnnounceText(a, slide);    // the same path as "Show" in the announcements tab
    return true;
}

// ---------------------------------------------------------------------------
// songs added from the tablet
// ---------------------------------------------------------------------------

// Turns lyrics copied from a web page into SoftProjector's song text:
// one block per verse, each block starting with its title line ("Куплет 1", "Припев").
// Blocks are separated by empty lines. A block that repeats is the chorus: it is kept once,
// because SoftProjector repeats the chorus after every verse by itself.
static QStringList formatPastedSong(QString text, const QString &lang, QString *detectedTitle = nullptr)
{
    const QString verseWord = lang == QLatin1String("en") ? QStringLiteral("Verse") : QStringLiteral("Куплет");
    const QString chorusWord = lang == QLatin1String("en") ? QStringLiteral("Chorus")
                             : lang == QLatin1String("ua") ? QStringLiteral("Приспів") : QStringLiteral("Припев");

    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    text.replace(QChar(0x00A0), QLatin1Char(' '));
    text.replace(QChar(0x2028), QLatin1Char('\n'));

    // Chords from song sites: lines made only of chords ("Am   G  C/E   D7") are dropped,
    // chords written inside the words in brackets ("[Am]Слава") are removed.
    {
        static const QRegularExpression chordTok(QStringLiteral(
            "^\\(?[A-H](#|b|♯|♭)?(m|maj|min|dim|aug|sus|add|M)?\\d*((sus|add|maj|dim|aug)\\d*|[+\\-°])*(/[A-H](#|b|♯|♭)?)?\\)?$"));
        static const QRegularExpression bracketChord(QStringLiteral(
            "\\[[A-H](#|b)?[a-z0-9#+/°]*\\]"));
        static const QRegularExpression extraTok(QStringLiteral("^(\\||-+|x\\d|х\\d|\\d+х|\\d+x|:|\\.|N\\.?C\\.?)$"));
        QStringList kept;
        const QStringList raw = text.split(QLatin1Char('\n'));
        static const QRegularExpression urlRe(QStringLiteral("(https?://|www\\.)\\S+"), QRegularExpression::CaseInsensitiveOption);
        for (QString line : raw)
        {
            line.remove(urlRe);      // links copied from the page ("https://holychords.pro/18535")
            line.remove(bracketChord);
            const QStringList toks = line.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
            bool chordsOnly = !toks.isEmpty();
            bool anyChord = false;
            for (const QString &t : toks)
            {
                if (chordTok.match(t).hasMatch())
                    anyChord = true;
                else if (!extraTok.match(t).hasMatch())
                {
                    chordsOnly = false;
                    break;
                }
            }
            if (chordsOnly && anyChord)
                continue;
            kept << line;
        }
        text = kept.join(QLatin1Char('\n'));
    }

    // split into blocks at empty lines, and also before a line that only names a part
    // ("3 куплет:", "Припев:") when the page had no empty lines there
    const QRegularExpression &labelLine = partNameLine();
    QList<QStringList> blocks;
    QStringList cur;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (QString line : lines)
    {
        line = line.trimmed();
        if (line.isEmpty())
        {
            if (!cur.isEmpty())
                blocks << cur;
            cur.clear();
            continue;
        }
        if (!cur.isEmpty() && labelLine.match(line).hasMatch())
        {
            blocks << cur;
            cur.clear();
        }
        cur << line;
    }
    if (!cur.isEmpty())
        blocks << cur;

    // Text without empty lines: cut it into blocks of 4 lines, unless title lines show the parts.
    if (blocks.size() == 1 && blocks.first().size() > 8)
    {
        const QStringList all = blocks.first();
        blocks.clear();
        QStringList part;
        for (const QString &l : all)
        {
            const bool isTitle = isStanzaTitle(l) || l.contains(QRegularExpression(QStringLiteral("^(припев|приспів|chorus)[:.]?$"), QRegularExpression::CaseInsensitiveOption));
            if ((isTitle && !part.isEmpty()) || (!isTitle && part.size() >= 4 && !isStanzaTitle(part.first())))
            {
                blocks << part;
                part.clear();
            }
            part << l;
        }
        if (!part.isEmpty())
            blocks << part;
    }

    // A single short line before the first verse is the song's name (web pages start with it).
    if (blocks.size() >= 2 && blocks.first().size() == 1 && blocks.first().first().length() <= 80
        && !isStanzaTitle(blocks.first().first())
        && !blocks.first().first().contains(QRegularExpression(QStringLiteral("^(\\d{1,2}\\s*[.)]|припев|приспів|chorus)"), QRegularExpression::CaseInsensitiveOption)))
    {
        if (detectedTitle)
            *detectedTitle = blocks.first().first();
        blocks.removeFirst();
    }

    static const QRegularExpression chorusRe(QStringLiteral("^(припев|приспів|chorus|refrain)\\s*[:.]?\\s*(.*)$"),
                                            QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression verseRe(QStringLiteral("^(\\d{1,2}\\s*[-–.]?\\s*(й|-й|ий)?\\s*)?(куплет|verse|strophe)\\s*(\\d*)\\s*[:.]?\\s*(.*)$"),
                                           QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression numRe(QStringLiteral("^(\\d{1,2})\\s*[.)]\\s+(.+)$"));

    struct Part { bool chorus; QStringList lines; };
    QList<Part> parts;
    for (QStringList b : std::as_const(blocks))
    {
        Part p{ false, QStringList() };
        QRegularExpressionMatch m = chorusRe.match(b.first());
        if (m.hasMatch())
        {
            p.chorus = true;
            b.removeFirst();
            if (!m.captured(2).isEmpty())
                b.prepend(m.captured(2));
        }
        else if ((m = verseRe.match(b.first())).hasMatch())
        {
            b.removeFirst();
            if (!m.captured(5).isEmpty())
                b.prepend(m.captured(5));
        }
        else if ((m = numRe.match(b.first())).hasMatch())
        {
            b[0] = m.captured(2);    // "1. Words" -> "Words"
        }
        else if (isStanzaTitle(b.first()))
        {
            b.removeFirst();         // other titles ("Слайд", "Вставка") become verses
        }
        p.lines = b;
        if (p.lines.isEmpty())
        {
            // a lone "Припев" line means "sing the chorus again": nothing to add
            continue;
        }
        parts << p;
    }

    // a block that appears twice is the chorus
    for (int i = 0; i < parts.size(); ++i)
    {
        for (int j = i + 1; j < parts.size(); ++j)
        {
            if (parts.at(j).lines == parts.at(i).lines)
            {
                parts[i].chorus = true;
                parts.removeAt(j);
                --j;
            }
        }
    }

    QStringList out;
    int verseNo = 0;
    bool chorusDone = false;
    for (const Part &p : std::as_const(parts))
    {
        if (p.chorus)
        {
            if (chorusDone)
                continue;    // only one chorus: the program repeats it
            chorusDone = true;
            out << chorusWord + QLatin1Char('\n') + p.lines.join(QLatin1Char('\n'));
        }
        else
        {
            ++verseNo;
            out << verseWord + QLatin1Char(' ') + QString::number(verseNo) + QLatin1Char('\n') + p.lines.join(QLatin1Char('\n'));
        }
    }
    return out;
}

static QString pastedSongTitle(const QString &title, const QStringList &blocks, const QString &detected)
{
    QString t = title.simplified();
    if (t.isEmpty())
        t = detected.simplified();
    if (t.isEmpty() && !blocks.isEmpty())
    {
        const QStringList l = blocks.first().split(QLatin1Char('\n'));
        if (l.size() > 1)
            t = l.at(1).simplified();
    }
    t.remove(QRegularExpression(QStringLiteral("[,.;:!?]+$")));
    if (t.length() > 120)
        t = t.left(120);
    return t;
}

QJsonObject SoftProjector::remoteSongPreview(const QString &title, const QString &text)
{
    QString detected;
    const QStringList blocks = formatPastedSong(text, remoteLang(), &detected);
    QJsonArray verses;
    for (const QString &b : blocks)
    {
        QStringList l = b.split(QLatin1Char('\n'));
        QJsonObject v;
        const QString label = l.takeFirst();
        v.insert(QStringLiteral("label"), label);
        v.insert(QStringLiteral("kind"), isStanzaRefrainTitle(label) ? QStringLiteral("chorus")
                                         : isStanzaVerseTitle(label) ? QStringLiteral("verse") : QStringLiteral("other"));
        v.insert(QStringLiteral("text"), l.join(QLatin1Char('\n')));
        verses.append(v);
    }
    QJsonObject out;
    out.insert(QStringLiteral("ok"), true);
    out.insert(QStringLiteral("title"), pastedSongTitle(title, blocks, detected));
    out.insert(QStringLiteral("titleFound"), !detected.isEmpty());   // a separate title line was in the text
    out.insert(QStringLiteral("verses"), verses);
    return out;
}

int SoftProjector::remoteAddSong(const QString &title, const QString &text, QString *bookName)
{
    const QString lang = remoteLang();
    QString detected;
    const QStringList blocks = formatPastedSong(text, lang, &detected);
    if (blocks.isEmpty())
        return 0;
    const QString songTitle = pastedSongTitle(title, blocks, detected);
    if (songTitle.isEmpty())
        return 0;
    return remoteStoreNewSong(songTitle, blocks.join(QLatin1Char('\n')), bookName);
}

int SoftProjector::remoteSaveSong(int id, const QString &title, const QJsonArray &blocks, QString *bookName, QString *error)
{
    const QString lang = remoteLang();
    const QString text = songTextFromBlocks(blocks, lang);
    if (text.isEmpty())
    {
        if (error)
            *error = QStringLiteral("No song text");
        return 0;
    }
    QString songTitle = title.simplified().left(120);
    if (songTitle.isEmpty())
    {
        const QStringList l = text.split(QLatin1Char('\n'));
        songTitle = l.size() > 1 ? l.at(1).simplified().left(120) : QString();
    }
    if (songTitle.isEmpty())
    {
        if (error)
            *error = QStringLiteral("No title");
        return 0;
    }
    if (id <= 0)
        return remoteStoreNewSong(songTitle, text, bookName);

    SongDatabase db;
    Song song = db.getSong(id);
    if (!songLooksValid(song))
    {
        if (error)
            *error = QStringLiteral("Song not found");
        return 0;
    }
    QSqlQuery q;
    q.prepare(QStringLiteral("UPDATE Songs SET title = ?, song_text = ? WHERE id = ?"));
    q.addBindValue(songTitle);
    q.addBindValue(text);
    q.addBindValue(id);
    if (!q.exec())
    {
        if (error)
            *error = QStringLiteral("Not saved");
        return 0;
    }
    if (bookName)
        *bookName = songbookNameById(song.songbook_id);
    songWidget->updateSongFromDatabase(id, id);
    statusBar()->showMessage(remoteText(lang, "Song corrected on the tablet: %1", "Песня исправлена с планшета: %1",
                                        "Пісню виправлено з планшета: %1").arg(songTitle), 15000);
    return id;
}

int SoftProjector::remoteStoreNewSong(const QString &songTitle, const QString &songText, QString *bookName)
{
    const QString lang = remoteLang();
    // All songs from the tablet go to one songbook; the operator sorts them later.
    const QString book = remoteText(lang, "New songs", "Новые песни", "Нові пісні");
    if (bookName)
        *bookName = book;
    QString bookId;
    bool newBook = false;
    {
        QSqlQuery q;
        q.prepare(QStringLiteral("SELECT id FROM Songbooks WHERE name = ?"));
        q.addBindValue(book);
        if (q.exec() && q.next())
            bookId = q.value(0).toString();
    }
    if (bookId.isEmpty())
    {
        QSqlQuery q;
        q.prepare(QStringLiteral("INSERT INTO Songbooks (name, info) VALUES (?, ?)"));
        q.addBindValue(book);
        q.addBindValue(remoteText(lang, "Songs added from the tablet. Move them to the right songbook later.",
                                  "Песни, добавленные с планшета. Позже перенесите их в нужный сборник.",
                                  "Пісні, додані з планшета. Пізніше перенесіть їх до потрібного збірника."));
        if (!q.exec())
            return 0;
        bookId = q.lastInsertId().toString();
        newBook = true;
    }

    int number = 1;
    {
        QSqlQuery q;
        q.prepare(QStringLiteral("SELECT MAX(number) FROM Songs WHERE songbook_id = ?"));
        q.addBindValue(bookId);
        if (q.exec() && q.next())
            number = q.value(0).toInt() + 1;
    }

    Song song;
    song.songbook_id = bookId;
    song.songbook_name = book;
    song.number = number;
    song.title = songTitle;
    song.songText = songText;
    song.saveNew();

    int id = 0;
    {
        QSqlQuery q;
        q.prepare(QStringLiteral("SELECT MAX(id) FROM Songs WHERE songbook_id = ? AND number = ?"));
        q.addBindValue(bookId);
        q.addBindValue(number);
        if (q.exec() && q.next())
            id = q.value(0).toInt();
    }
    if (id <= 0)
        return 0;

    SongDatabase db;
    Song saved = db.getSong(id);
    saved.songbook_name = book;
    songWidget->remoteAddSong(saved, newBook);
    statusBar()->showMessage(remoteText(lang, "Song added from the tablet: %1 (songbook \"%2\")",
                                        "С планшета добавлена песня: %1 (сборник «%2»)",
                                        "З планшета додано пісню: %1 (збірник «%2»)").arg(songTitle, book), 15000);
    return id;
}


bool SoftProjector::remoteDeleteAnnouncement(int id, QString *title)
{
    if (!announceWidget->deleteAnnouncementById(id, title))
        return false;
    statusBar()->showMessage(remoteText(remoteLang(), "Announcement deleted from the tablet: %1",
                                        "С планшета удалено объявление: %1",
                                        "З планшета видалено оголошення: %1").arg(title ? *title : QString()), 15000);
    return true;
}

bool SoftProjector::remoteDeleteSlideShow(int id, QString *name)
{
    if (!pictureWidget->deleteSlideShowById(id, name))
        return false;
    statusBar()->showMessage(remoteText(remoteLang(), "Presentation deleted from the tablet: %1",
                                        "С планшета удалена презентация: %1",
                                        "З планшета видалено презентацію: %1").arg(name ? *name : QString()), 15000);
    return true;
}

QJsonObject SoftProjector::remoteSlideShows()
{
    QJsonObject o;
    o.insert(QStringLiteral("ok"), true);
    QJsonArray list;

    // pictures put into the Pictures tab on the computer but not saved: first in the list, id 0
    QString unsavedName;
    const QList<SlideShowItem> unsaved = pictureWidget->unsavedSlides(&unsavedName);
    if (!unsaved.isEmpty())
    {
        const QString lang = remoteLang();
        QJsonObject item;
        item.insert(QStringLiteral("id"), 0);
        item.insert(QStringLiteral("name"), unsavedName.isEmpty()
                        ? remoteText(lang, "Pictures on the computer", "Картинки на компьютере", "Картинки на комп'ютері")
                        : unsavedName);
        item.insert(QStringLiteral("count"), unsaved.size());
        item.insert(QStringLiteral("unsaved"), true);
        item.insert(QStringLiteral("v"), pictureWidget->slideShowsSignature());
        list.append(item);
    }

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
    if (showId == 0)
    {
        const QList<SlideShowItem> unsaved = pictureWidget->unsavedSlides(nullptr);
        if (index < 0 || index >= unsaved.size())
            return QByteArray();
        const SlideShowItem &it = unsaved.at(index);
        QPixmap pix = !it.imagePreview.isNull() ? it.imagePreview
                    : it.image.scaled(400, 400, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QByteArray out;
        QBuffer buf(&out);
        buf.open(QIODevice::WriteOnly);
        pix.save(&buf, "JPG", 85);
        return out;
    }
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
    if (showId == 0)
    {
        QString name;
        QList<SlideShowItem> unsaved = pictureWidget->unsavedSlides(&name);
        if (unsaved.isEmpty())
            return false;
        index = qBound(0, index, int(unsaved.size()) - 1);
        setPictureList(unsaved, index, name);
        return true;
    }
    if (showId < 0)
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

    remoteFollowAction = remoteMenu->addAction(QString());
    remoteFollowAction->setMenuRole(QAction::NoRole);
    remoteFollowAction->setCheckable(true);
    remoteFollowAction->setChecked(QSettings().value(QStringLiteral("Remote/followSelect"), true).toBool());
    connect(remoteFollowAction, &QAction::toggled, this, [](bool on) {
        QSettings().setValue(QStringLiteral("Remote/followSelect"), on);
    });

    remoteQrAction = remoteMenu->addAction(QString());
    remoteQrAction->setMenuRole(QAction::NoRole);
    connect(remoteQrAction, &QAction::triggered, this, &SoftProjector::remoteShowQrCode);

    remoteDevicesAction = remoteMenu->addAction(QString());
    remoteDevicesAction->setMenuRole(QAction::NoRole);
    connect(remoteDevicesAction, &QAction::triggered, this, &SoftProjector::showRemoteDevices);

    // The status bar is only shown while the web remote is switched on.
    remoteStatusLabel = new QLabel(this);
    statusBar()->addPermanentWidget(remoteStatusLabel);
    statusBar()->setVisible(false);

    connect(remoteServer, &RemoteServer::statusChanged, this, &SoftProjector::updateRemoteStatus);
    connect(remoteServer, &RemoteServer::remoteAction, this, [this](const QString &text) {
        statusBar()->showMessage(text, 5000);
    });

    setupPresentations();
    setupUpdater();
    setupSync();
    setupReports();
    setupKeys();
    setupPlans();
    setupVoice();
    setupSongStats();
    setupLayoutMemory();
    setupDrawingMenu();
    setupKnownSongs();
    retranslateRemote();
}

// A big QR code: the tablet's camera opens the remote, the PIN is asked as usual.
void SoftProjector::remoteShowQrCode()
{
    const QString lang = remoteLang();
    if (!remoteServer->isEnabled())
    {
        QMessageBox::information(this, remoteQrAction->text(),
            remoteText(lang, "Switch on the web remote first: Web remote > Web remote settings.",
                       "Сначала включите веб-пульт: «Веб-пульт» > «Настройки веб-пульта».",
                       "Спочатку увімкніть веб-пульт: «Веб-пульт» > «Налаштування веб-пульта»."));
        return;
    }
    const QString url = remoteServer->bestUrl(remoteServer->port());
    QDialog dialog(this);
    dialog.setWindowTitle(remoteText(lang, "Connect a tablet", "Подключение планшета", "Підключення планшета"));
    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QLabel *hint = new QLabel(remoteText(lang,
        "Open the camera on the tablet or phone and point it at the code. The PIN is asked after that.",
        "Откройте камеру на планшете или телефоне и наведите её на код. После этого спросят PIN-код.",
        "Відкрийте камеру на планшеті чи телефоні й наведіть її на код. Після цього запитають PIN-код."), &dialog);
    hint->setWordWrap(true);
    hint->setAlignment(Qt::AlignCenter);
    QLabel *code = new QLabel(&dialog);
    code->setPixmap(remoteQrPixmap(url, 360));
    code->setAlignment(Qt::AlignCenter);
    QLabel *address = new QLabel(url, &dialog);
    address->setAlignment(Qt::AlignCenter);
    address->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont f = address->font();
    f.setPointSize(f.pointSize() + 4);
    address->setFont(f);
    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(hint);
    layout->addWidget(code);
    layout->addWidget(address);
    layout->addWidget(buttons);
    dialog.exec();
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
    remoteFollowAction->setText(remoteText(lang, "Open here the song chosen on a tablet",
                                           "Песню, выбранную на планшете, сразу открывать здесь",
                                           "Пісню, вибрану на планшеті, одразу відкривати тут"));
    remoteQrAction->setText(remoteText(lang, "QR code for connecting a tablet...",
                                       "QR-код для подключения планшета...",
                                       "QR-код для підключення планшета..."));
    remoteDevicesAction->setText(remoteText(lang, "Connected devices...",
                                            "Подключённые устройства...",
                                            "Підключені пристрої..."));
    retranslateUpdater();
    retranslateSync();
    retranslateKeys();
    retranslatePlans();
    retranslateVoice();
    retranslateSongStats();
    retranslateDrawingMenu();
    retranslateKnownSongs();
    mediaPlayer->retranslateSources(remoteLang());
    retranslateReports();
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
