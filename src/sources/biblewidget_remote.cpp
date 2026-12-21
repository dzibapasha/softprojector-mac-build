/***************************************************************************
//
//  SoftProjector - an open source media projection software
//  Web remote support for the Bible tab.
//
//  Reading (books, chapters, search) goes straight to the database and never
//  touches the operator's Bible tab. Showing a verse selects it in the
//  operator's Bible tab and sends it to the projector exactly like a double
//  click would, so themes, secondary Bibles and the history keep working.
//
***************************************************************************/

#include "../headers/biblewidget.hpp"
#include "ui_biblewidget.h"

#include <QHash>
#include <QItemSelection>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>
#include <QSqlQuery>

static QString bibleNormalize(const QString &text)
{
    QString r = text.toLower();
    r.replace(QChar(0x0451), QChar(0x0435)); // "ё" -> "е"
    return r;
}

// Book names are compared loosely, so that "иоанна 3:16" finds "От Иоанна", "1 кор" finds
// "1-е Коринфянам" and "1иоанна" finds "1-е Иоанна". Smaller number = better match, -1 = no match.
static QString bookKey(const QString &text)
{
    QString r = bibleNormalize(text);
    r.replace(QRegularExpression(QStringLiteral("(\\d)\\s*-?\\s*(ое|ая|е|я)(?=\\s|$)")), QStringLiteral("\\1"));
    r.replace(QRegularExpression(QStringLiteral("(\\d)(?=\\p{L})")), QStringLiteral("\\1 "));
    r.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\d]+")), QStringLiteral(" "));
    return r.simplified();
}

static int bookMatch(const QString &bookName, const QString &token)
{
    const QString b = bookKey(bookName);
    const QString t = bookKey(token);
    if (t.isEmpty())
        return -1;
    if (b.startsWith(t))
        return 0;
    static const QStringList prefixes = { QStringLiteral("от "), QStringLiteral("книга "), QStringLiteral("послание "), QStringLiteral("від ") };
    for (const QString &pre : prefixes)
    {
        if (b.startsWith(pre) && b.mid(pre.length()).startsWith(t))
            return 1;
    }
    if (t.length() >= 3)
    {
        const QStringList words = b.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        for (const QString &w : words)
        {
            if (w.startsWith(t))
                return 2;
        }
    }
    return -1;
}

static QList<int> matchBooks(const QList<BibleBook> &books, const QString &token)
{
    QList<QPair<int, int>> hits; // (score, index)
    for (int i = 0; i < books.size(); ++i)
    {
        const int sc = bookMatch(books.at(i).book, token);
        if (sc >= 0)
            hits.append(qMakePair(sc, i));
    }
    std::stable_sort(hits.begin(), hits.end(), [](const QPair<int, int> &a, const QPair<int, int> &b) { return a.first < b.first; });
    QList<int> out;
    for (const auto &h : std::as_const(hits))
        out.append(h.second);
    return out;
}

static int findBookIndex(const QList<BibleBook> &books, const QString &name)
{
    for (int i = 0; i < books.size(); ++i)
    {
        if (books.at(i).book == name)
            return i;
    }
    return -1;
}

static QJsonObject refResult(const QString &book, int chapter, int verse, int to)
{
    QJsonObject r;
    r.insert(QStringLiteral("kind"), QStringLiteral("ref"));
    r.insert(QStringLiteral("book"), book);
    r.insert(QStringLiteral("chapter"), chapter);
    r.insert(QStringLiteral("verse"), verse);
    r.insert(QStringLiteral("to"), to);
    return r;
}

QJsonObject BibleWidget::remoteBooksJson()
{
    QJsonObject o;
    o.insert(QStringLiteral("ok"), true);
    o.insert(QStringLiteral("bible"), bible.getBibleName());

    QJsonArray list;
    const QList<BibleBook> books = bible.books;
    for (const BibleBook &b : books)
    {
        QJsonObject item;
        item.insert(QStringLiteral("name"), b.book);
        item.insert(QStringLiteral("chapters"), b.chapterCount);
        list.append(item);
    }
    o.insert(QStringLiteral("books"), list);
    return o;
}

QJsonObject BibleWidget::remoteChapterJson(const QString &bookName, int chapter)
{
    const QList<BibleBook> books = bible.books;
    const int bi = findBookIndex(books, bookName);
    if (bi < 0 || chapter < 1 || chapter > books.at(bi).chapterCount)
        return QJsonObject();

    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT verse, verse_text FROM BibleVerse "
                             "WHERE bible_id = ? AND book = ? AND chapter = ? ORDER BY rowid"));
    q.addBindValue(mySettings.operatorBible);
    q.addBindValue(books.at(bi).bookId.toInt());
    q.addBindValue(chapter);
    if (!q.exec())
        return QJsonObject();

    // Rows with the same verse number are joined, the same way the Bible tab does it.
    QList<int> numbers;
    QStringList texts;
    while (q.next())
    {
        const int v = q.value(0).toInt();
        const QString t = q.value(1).toString().trimmed();
        if (!numbers.isEmpty() && numbers.last() == v)
            texts.last() = texts.last().simplified() + QLatin1Char(' ') + t;
        else
        {
            numbers.append(v);
            texts.append(t);
        }
    }

    QJsonArray verses;
    for (int i = 0; i < numbers.size(); ++i)
    {
        QJsonObject v;
        v.insert(QStringLiteral("n"), numbers.at(i));
        v.insert(QStringLiteral("text"), texts.at(i));
        verses.append(v);
    }

    QJsonObject o;
    o.insert(QStringLiteral("ok"), true);
    o.insert(QStringLiteral("book"), bookName);
    o.insert(QStringLiteral("chapter"), chapter);
    o.insert(QStringLiteral("chapters"), books.at(bi).chapterCount);
    o.insert(QStringLiteral("verses"), verses);
    return o;
}

QJsonObject BibleWidget::remoteSearchJson(const QString &query)
{
    QJsonObject out;
    out.insert(QStringLiteral("ok"), true);
    QJsonArray results;

    const QString qn = bibleNormalize(query).simplified();
    const QList<BibleBook> books = bible.books;
    if (qn.isEmpty() || books.isEmpty())
    {
        out.insert(QStringLiteral("results"), results);
        return out;
    }

    // 1) "Иоанна 3:16", "иоанна 3 16-17", "1 кор 13", or just the beginning of a book name
    QRegularExpression refRe(QStringLiteral(
        "^(.+?)\\s*(\\d+)(?:\\s*[:.,]\\s*(\\d+)|\\s+(\\d+))?(?:\\s*[-\\x{2013}]\\s*(\\d+))?$"));
    const QRegularExpressionMatch m = refRe.match(qn);
    int refCount = 0;
    if (m.hasMatch())
    {
        const QString token = m.captured(1).trimmed();
        const int chapter = m.captured(2).toInt();
        int verse = m.captured(3).isEmpty() ? m.captured(4).toInt() : m.captured(3).toInt();
        int to = m.captured(5).toInt();
        if (to < verse)
            to = verse;
        const QList<int> found = matchBooks(books, token);
        for (int k = 0; k < found.size() && refCount < 8; ++k)
        {
            const int i = found.at(k);
            if (chapter < 1 || chapter > books.at(i).chapterCount)
                continue;
            results.append(refResult(books.at(i).book, chapter, verse, to));
            ++refCount;
        }
    }
    else
    {
        const QList<int> found = matchBooks(books, qn);
        for (int k = 0; k < found.size() && refCount < 8; ++k)
        {
            results.append(refResult(books.at(found.at(k)).book, 1, 0, 0));
            ++refCount;
        }
    }

    // 2) words from the verse text
    if (qn.length() >= 3)
    {
        const QString bibleId = mySettings.operatorBible;

        qint64 changes = -1;
        QSqlQuery cq;
        if (cq.exec(QStringLiteral("SELECT total_changes()")) && cq.next())
            changes = cq.value(0).toLongLong();

        if (remoteIndex.isEmpty() || remoteIndexBibleId != bibleId || remoteIndexChanges != changes)
        {
            remoteIndex.clear();
            QSqlQuery vq;
            vq.prepare(QStringLiteral("SELECT book, chapter, verse, verse_text FROM BibleVerse WHERE bible_id = ?"));
            vq.addBindValue(bibleId);
            if (vq.exec())
            {
                while (vq.next())
                {
                    RemoteBibleVerse e;
                    e.book = vq.value(0).toInt();
                    e.chapter = vq.value(1).toInt();
                    e.verse = vq.value(2).toInt();
                    e.text = vq.value(3).toString().trimmed();
                    e.textN = bibleNormalize(e.text);
                    remoteIndex.append(e);
                }
            }
            remoteIndexBibleId = bibleId;
            remoteIndexChanges = changes;
        }

        QHash<int, QString> names;
        for (const BibleBook &b : books)
            names.insert(b.bookId.toInt(), b.book);

        QStringList terms = qn.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        int found = 0;
        // First the words as typed; if no verse has them all, a second pass ignores word endings
        // ("обречен" finds "обречены", "обреченного"), since Russian words change their endings.
        for (int pass = 0; pass < 2 && found == 0; ++pass)
        {
        if (pass == 1)
        {
            bool changed = false;
            for (QString &t : terms)
            {
                if (t.size() > 5)
                {
                    t.chop(t.size() > 7 ? 3 : 2);
                    changed = true;
                }
            }
            if (!changed)
                break;
        }
        for (int i = 0; i < remoteIndex.size() && found < 40; ++i)
        {
            const RemoteBibleVerse &e = remoteIndex.at(i);
            bool all = true;
            for (const QString &t : terms)
            {
                if (!e.textN.contains(t))
                {
                    all = false;
                    break;
                }
            }
            if (!all || !names.contains(e.book))
                continue;

            QJsonObject r;
            r.insert(QStringLiteral("kind"), QStringLiteral("text"));
            r.insert(QStringLiteral("book"), names.value(e.book));
            r.insert(QStringLiteral("chapter"), e.chapter);
            r.insert(QStringLiteral("verse"), e.verse);
            r.insert(QStringLiteral("to"), e.verse);
            r.insert(QStringLiteral("text"), e.text.left(200));
            results.append(r);
            ++found;
        }
        }
    }

    out.insert(QStringLiteral("results"), results);
    return out;
}

bool BibleWidget::remoteSelect(const QString &bookName, int chapter, int firstVerse, int lastVerse)
{
    if (ui->listBook->count() == 0 || firstVerse < 1)
        return false;
    if (lastVerse < firstVerse)
        lastVerse = firstVerse;

    // If the operator typed something in the book filter, the book may be hidden. Show all books again.
    QList<QListWidgetItem *> found = ui->listBook->findItems(bookName, Qt::MatchExactly);
    if (found.isEmpty() && !ui->lineEditBook->text().isEmpty())
    {
        ui->lineEditBook->clear();
        found = ui->listBook->findItems(bookName, Qt::MatchExactly);
    }
    if (found.isEmpty())
        return false;

    const int bookRow = ui->listBook->row(found.first());
    if (ui->listBook->currentRow() != bookRow)
        ui->listBook->setCurrentRow(bookRow);   // fills the chapter numbers

    if (chapter < 1 || chapter > ui->listChapterNum->count())
        return false;
    if (ui->listChapterNum->currentRow() != chapter - 1)
        ui->listChapterNum->setCurrentRow(chapter - 1); // loads the verses of the chapter

    // Verse numbers are not always the same as row numbers, so look them up in the list.
    int firstRow = -1;
    int lastRow = -1;
    for (int i = 0; i < ui->chapter_preview_list->count(); ++i)
    {
        const QString t = ui->chapter_preview_list->item(i)->text();
        const int n = t.left(t.indexOf(QLatin1Char('.'))).toInt();
        if (n == firstVerse && firstRow < 0)
            firstRow = i;
        if (n >= firstVerse && n <= lastVerse)
            lastRow = i;
    }
    if (firstRow < 0 || lastRow < firstRow)
        return false;

    ui->chapter_preview_list->clearSelection();
    ui->chapter_preview_list->setCurrentRow(firstRow);
    QItemSelection sel;
    sel.select(ui->chapter_preview_list->model()->index(firstRow, 0, QModelIndex()),
               ui->chapter_preview_list->model()->index(lastRow, 0, QModelIndex()));
    ui->chapter_preview_list->selectionModel()->select(sel, QItemSelectionModel::Select);
    return true;
}
