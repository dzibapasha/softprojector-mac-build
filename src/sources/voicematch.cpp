#include "../headers/voicematch.hpp"
#include "../headers/biblesmartsearch.hpp"

#include <QHash>
#include <QSet>
#include <QSqlQuery>
#include <QStringList>
#include <algorithm>

namespace {

// ---------------------------------------------------------------------------
// numbers said as words
// ---------------------------------------------------------------------------

const QHash<QString, int> &cardinals()
{
    static const QHash<QString, int> h = [] {
        QHash<QString, int> m;
        const struct { const char *w; int v; } list[] = {
            {"один",1},{"одна",1},{"одно",1},{"одну",1},{"два",2},{"две",2},{"дві",2},{"три",3},{"четыре",4},{"чотири",4},
            {"пять",5},{"шесть",6},{"шість",6},{"семь",7},{"сім",7},{"восемь",8},{"вісім",8},{"девять",9},{"десять",10},
            {"одиннадцать",11},{"одинадцять",11},{"двенадцать",12},{"дванадцять",12},{"тринадцать",13},{"тринадцять",13},
            {"четырнадцать",14},{"чотирнадцять",14},{"пятнадцать",15},{"пятнадцять",15},{"шестнадцать",16},{"шістнадцять",16},
            {"семнадцать",17},{"сімнадцять",17},{"восемнадцать",18},{"вісімнадцять",18},{"девятнадцать",19},{"девятнадцять",19},
            {"двадцать",20},{"двадцять",20},{"тридцать",30},{"тридцять",30},{"сорок",40},{"пятьдесят",50},{"пятдесят",50},
            {"шестьдесят",60},{"шістдесят",60},{"семьдесят",70},{"сімдесят",70},{"восемьдесят",80},{"вісімдесят",80},
            {"девяносто",90},{"сто",100},{"двести",200},{"двісті",200},{"триста",300},{"четыреста",400},{"чотириста",400},
            {"пятьсот",500},{"пятсот",500},{"шестьсот",600},{"шістсот",600},{"семьсот",700},{"сімсот",700},
            {"восемьсот",800},{"вісімсот",800},{"девятьсот",900},{"девятсот",900},
            {"другий",2},{"друга",2},{"другу",2},{"другого",2},{"другому",2},{"другій",2},{"друге",2}
        };
        for (const auto &e : list)
            m.insert(QString::fromUtf8(e.w), e.v);
        return m;
    }();
    return h;
}

// ordinal stems ("третий", "третью", "шестнадцатого"...), longest first
const QList<QPair<QString, int>> &ordinals()
{
    static const QList<QPair<QString, int>> l = [] {
        const struct { const char *w; int v; } list[] = {
            {"одиннадцат",11},{"одинадцят",11},{"двенадцат",12},{"дванадцят",12},{"тринадцат",13},{"тринадцят",13},
            {"четырнадцат",14},{"чотирнадцят",14},{"пятнадцат",15},{"пятнадцят",15},{"шестнадцат",16},{"шістнадцят",16},
            {"семнадцат",17},{"сімнадцят",17},{"восемнадцат",18},{"вісімнадцят",18},{"девятнадцат",19},{"девятнадцят",19},
            {"двадцат",20},{"двадцят",20},{"тридцат",30},{"тридцят",30},{"сороков",40},{"пятидесят",50},{"пятдесят",50},
            {"шестидесят",60},{"шістдесят",60},{"семидесят",70},{"сімдесят",70},{"восьмидесят",80},{"вісімдесят",80},
            {"девяност",90},{"двухсот",200},{"двохсот",200},{"трехсот",300},{"трьохсот",300},{"четырехсот",400},
            {"пятисот",500},{"сот",100},
            {"перв",1},{"перш",1},{"втор",2},{"трет",3},{"четверт",4},{"пят",5},{"шест",6},{"шост",6},{"седьм",7},
            {"сьом",7},{"восьм",8},{"девят",9},{"десят",10}
        };
        QList<QPair<QString, int>> out;
        for (const auto &e : list)
            out.append(qMakePair(QString::fromUtf8(e.w), e.v));
        std::stable_sort(out.begin(), out.end(), [](const QPair<QString, int> &a, const QPair<QString, int> &b) {
            return a.first.size() > b.first.size();
        });
        return out;
    }();
    return l;
}

int numberWord(const QString &w)
{
    const auto it = cardinals().constFind(w);
    if (it != cardinals().constEnd())
        return it.value();
    for (const auto &o : ordinals())
        if (w.startsWith(o.first) && w.size() - o.first.size() <= 4 && w.size() > o.first.size())
            return o.second;
    return -1;
}

// words that may stand between a book and its numbers
const QSet<QString> &refFillers()
{
    static const QSet<QString> s = [] {
        QSet<QString> m;
        for (const char *w : { "глава", "главы", "главу", "главе", "глав", "главой", "стих", "стиха", "стихи", "стихе", "стихов",
                               "стихам", "стихах", "розділ", "розділу", "розділі", "розділ", "вірш", "вірша", "вірші", "віршів",
                               "віршу", "с", "со", "з", "із", "и", "і", "й", "та", "в", "во", "у", "на", "й", "я", "е", "го", "ый",
                               "ий", "ой", "ая", "ую", "ом", "читаем", "прочитаем", "читаємо", "прочитаємо", "открываем", "откроем",
                               "відкриваємо", "відкриємо", "начиная", "починаючи", "по", "до", "это", "це" })
            m.insert(QString::fromUtf8(w));
        return m;
    }();
    return s;
}

// words around book names that are left out ("Евангелие от Иоанна" = "Иоанна")
const QSet<QString> &nameFillers()
{
    static const QSet<QString> s = [] {
        QSet<QString> m;
        for (const char *w : { "от", "к", "ко", "книга", "книги", "книгу", "книге", "книзі", "евангелие", "евангелия", "евангелии",
                               "евангелию", "євангеліє", "євангелія", "євангелії", "послание", "послания", "послании", "посланию",
                               "послання", "посланні", "святого", "святе", "апостола", "пророка", "від", "до", "е", "я", "й", "ое", "ая",
                               "соборное", "соборного" })
            m.insert(QString::fromUtf8(w));
        return m;
    }();
    return s;
}

bool wordMatches(const QString &t, const QString &n)
{
    if (t == n)
        return true;
    const bool td = t.at(0).isDigit(), nd = n.at(0).isDigit();
    if (td || nd)
        return false;
    int common = 0;
    const int lim = qMin(t.size(), n.size());
    while (common < lim && t.at(common) == n.at(common))
        ++common;
    if (n.size() <= 4)
        return common >= qMax(3, int(n.size()) - 1) && qAbs(int(t.size()) - int(n.size())) <= 2;
    // other endings of the same name ("Римлянам" / "Римлян", "Бытие" / "Бытия"),
    // but not another word that only starts alike ("откроем" is not "Откровение")
    return common >= qMax(4, int(n.size()) - 3) && t.size() - common <= 3;
}

struct BookName
{
    int id;
    QStringList words;
};

struct BookTable
{
    QList<BookName> names;       // every spelling, all Bibles
    QHash<int, int> chapters;    // id -> number of chapters
    QString key;
};

BookTable &bookTable()
{
    static BookTable t;
    QSqlQuery cq;
    QString key;
    if (cq.exec(QStringLiteral("SELECT COUNT(*), COALESCE(SUM(chapter_count),0) FROM BibleBooks")) && cq.next())
        key = cq.value(0).toString() + QLatin1Char('/') + cq.value(1).toString();
    if (key == t.key && !t.names.isEmpty())
        return t;
    t = BookTable();
    t.key = key;
    QSqlQuery q;
    QSet<QString> seen;
    if (q.exec(QStringLiteral("SELECT id, book_name, chapter_count FROM BibleBooks")))
    {
        while (q.next())
        {
            const int id = q.value(0).toInt();
            const QString name = q.value(1).toString();
            t.chapters[id] = qMax(t.chapters.value(id), q.value(2).toInt());
            QStringList words;
            for (const QString &w : smartBibleNormalize(name).split(QLatin1Char(' '), Qt::SkipEmptyParts))
                if (!nameFillers().contains(w))
                    words << w;
            if (words.isEmpty())
                continue;
            const QString k = QString::number(id) + QLatin1Char(':') + words.join(QLatin1Char(' '));
            if (seen.contains(k))
                continue;
            seen.insert(k);
            t.names.append({ id, words });
            // "псалом 22" for the Psalter ("Псалтирь", "Псалми")
            if (words.size() == 1 && words.first().startsWith(QStringLiteral("псал")))
            {
                t.names.append({ id, { QStringLiteral("псалом") } });
                t.names.append({ id, { QStringLiteral("псалмі") } });
            }
        }
    }
    return t;
}

QStringList tokensOf(const QString &text)
{
    return spokenNumbersToDigits(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

bool isNumber(const QString &t)
{
    return !t.isEmpty() && t.at(0).isDigit();
}

} // namespace

QString spokenNumbersToDigits(const QString &text)
{
    const QStringList words = smartBibleNormalize(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QStringList out;
    int total = -1;     // number being put together
    int lastLevel = 0;  // 3 = hundreds, 2 = tens or teens, 1 = units
    auto flush = [&]() {
        if (total >= 0)
            out << QString::number(total);
        total = -1;
        lastLevel = 0;
    };
    for (const QString &w : words)
    {
        const int v = numberWord(w);
        if (v < 0)
        {
            flush();
            out << w;
            continue;
        }
        const int level = v >= 100 ? 3 : (v >= 10 ? 2 : 1);
        if (total >= 0 && level < lastLevel && !(lastLevel == 2 && v >= 10))
        {
            total += v; // "двести" + "сорок" + "пять"
            lastLevel = level;
        }
        else
        {
            flush();
            total = v;
            lastLevel = level;
        }
    }
    flush();
    return out.join(QLatin1Char(' '));
}

QList<SpokenRef> findSpokenRefs(const QString &text)
{
    QList<SpokenRef> refs;
    const BookTable &bt = bookTable();
    if (bt.names.isEmpty())
        return refs;
    QStringList all = tokensOf(text);
    QStringList tok;
    for (const QString &t : all)
        if (!nameFillers().contains(t) || t == QStringLiteral("до"))
            tok << t;

    for (int i = 0; i < tok.size(); ++i)
    {
        // the longest book name that starts here
        int bestId = 0, bestLen = 0;
        for (const BookName &bn : bt.names)
        {
            const int k = bn.words.size();
            if (k <= bestLen || i + k > tok.size())
                continue;
            bool ok = true;
            for (int j = 0; j < k && ok; ++j)
                ok = wordMatches(tok.at(i + j), bn.words.at(j));
            if (ok)
            {
                bestId = bn.id;
                bestLen = k;
            }
        }
        if (!bestId)
            continue;

        // numbers after the name: chapter, verse, "по" / "до" last verse
        QList<int> nums;
        int unknown = 0;
        int j = i + bestLen;
        for (; j < tok.size() && j < i + bestLen + 10 && nums.size() < 3; ++j)
        {
            const QString &t = tok.at(j);
            if (isNumber(t))
            {
                if (nums.size() == 2)
                {
                    // a third number only after "по", "до", "и" (a range)
                    const QString prev = tok.at(j - 1);
                    if (prev != QStringLiteral("по") && prev != QStringLiteral("до") && prev != QStringLiteral("и") && prev != QStringLiteral("і"))
                        break;
                }
                nums << t.toInt();
                unknown = 0;
                continue;
            }
            if (refFillers().contains(t))
                continue;
            if (nums.isEmpty())
            {
                bool otherBook = false;
                for (const BookName &bn : bt.names)
                    if (bn.words.size() == 1 && wordMatches(t, bn.words.first()))
                        otherBook = true;
                if (otherBook)
                    break; // "откроем ... Иоанна 3": the numbers belong to the later name
            }
            if (++unknown > (nums.isEmpty() ? 2 : 3))
                break;
        }
        // or the chapter just before the name: "двадцать второй псалом", "в третьей главе от Иоанна"
        if (nums.isEmpty())
        {
            for (int b = i - 1; b >= 0 && b >= i - 3; --b)
            {
                if (isNumber(tok.at(b)))
                {
                    nums << tok.at(b).toInt();
                    break;
                }
                if (!refFillers().contains(tok.at(b)))
                    break;
            }
        }
        if (nums.isEmpty())
            continue;
        SpokenRef r;
        r.bookId = bestId;
        r.chapter = nums.at(0);
        r.verse = nums.size() > 1 ? nums.at(1) : 0;
        r.to = nums.size() > 2 ? nums.at(2) : r.verse;
        const int maxCh = bt.chapters.value(bestId);
        if (r.chapter < 1 || (maxCh > 0 && r.chapter > maxCh) || r.verse > 176 || r.to < r.verse || r.to - r.verse > 30)
            continue;
        refs.append(r);
        i = j - 1;
    }
    return refs;
}

// The verse being read now, by words in the same order (tolerates misheard words and verse ends).
static SpokenRef findReadVerseInOrder(const QString &text, double *score, const SpokenRef &near)
{
    SpokenRef out;
    static const double T = qEnvironmentVariableIsSet("SP_READ_T") ? qEnvironmentVariable("SP_READ_T").toDouble() : 18.0;
    const QList<SmartBibleHit> hits = smartBibleReadSearch(text, 12);
    if (hits.isEmpty())
        return out;
    auto adjacent = [](const SmartBibleHit &a, const SmartBibleHit &b) {
        return a.book == b.book && a.chapter == b.chapter && qAbs(a.verse - b.verse) <= 2;
    };
    SmartBibleHit top = hits.first();
    // after a verse named or read, the next verses of that chapter are expected
    if (near.bookId)
        for (const SmartBibleHit &c : hits)
            if (c.book == near.bookId && c.chapter == near.chapter && c.verse >= near.verse - 1 && c.verse <= near.to + 3
                && c.score >= 0.6 * T && c.score >= 0.5 * top.score)
            {
                top = c;
                break;
            }
    if (top.score < T && !(near.bookId && top.book == near.bookId && top.chapter == near.chapter && top.score >= 0.6 * T))
        return out;
    // the same words somewhere else (parallel passages, repeated lists): not sure which one
    const bool nearTop = near.bookId && top.book == near.bookId && top.chapter == near.chapter;
    if (!nearTop)
        for (const SmartBibleHit &c : hits)
            if (!adjacent(c, top) && c.score >= 0.85 * top.score)
                return out;
    // several verses in what was heard: the one read last
    SmartBibleHit now = top;
    for (const SmartBibleHit &c : hits)
        if (c.book == top.book && c.chapter == top.chapter && qAbs(c.verse - top.verse) <= 4
            && c.score >= 0.55 * T && c.end > now.end)
            now = c;
    out.bookId = now.book;
    out.chapter = now.chapter;
    out.verse = now.verse;
    out.to = now.verse;
    if (score)
        *score = now.score;
    return out;
}

static SpokenRef findReadVerseByPieces(const QString &text, double *score, const SpokenRef &near);

SpokenRef findReadVerse(const QString &text, double *score, const SpokenRef &near)
{
    if (qEnvironmentVariableIsSet("SP_READ_OLD"))
        return findReadVerseByPieces(text, score, near);
    // (the older search by pieces is kept for comparison: it is slower and misses more misheard words)
    return findReadVerseInOrder(text, score, near);
}

static SpokenRef findReadVerseByPieces(const QString &text, double *score, const SpokenRef &near)
{
    SpokenRef best;
    double bestScore = 0;
    const QStringList words = smartBibleNormalize(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (words.size() < 5)
        return best;
    // pieces of the heard text: the verse may be a part of what was said
    QList<QPair<int, int>> pieces;
    const int len = 12;
    if (words.size() <= len)
        pieces.append(qMakePair(0, int(words.size())));
    else
    {
        for (int s = 0; s + len <= words.size(); s += 6)
            pieces.append(qMakePair(s, len));
        pieces.append(qMakePair(int(words.size()) - len, len));
    }
    for (const auto &p : std::as_const(pieces))
    {
        const QString piece = words.mid(p.first, p.second).join(QLatin1Char(' '));
        const QList<SmartBibleHit> hits = smartBibleSearch(piece, 6);
        if (hits.isEmpty())
            continue;
        SmartBibleHit h = hits.first();
        double margin = hits.size() > 1 ? h.score - hits.at(1).score : h.score;
        // The verse right after the one being read (or the same) wins over a look-alike elsewhere:
        // "дабы всякий верующий..." is both John 3:15 and the end of 3:16.
        if (near.bookId)
        {
            for (const SmartBibleHit &c : hits)
            {
                if (c.book == near.bookId && c.chapter == near.chapter && c.verse >= near.verse && c.verse <= near.to + 1
                    && c.score >= h.score - 0.35 && c.matched >= 4)
                {
                    h = c;
                    margin = 1.0;
                    break;
                }
            }
        }
        // clearly one verse: enough words found, and well ahead of the next candidate
        if (h.matched < 4 || h.score < 0.9 || (margin < 0.25 && h.score < 1.4))
            continue;
        if (h.score > bestScore)
        {
            bestScore = h.score;
            best.bookId = h.book;
            best.chapter = h.chapter;
            best.verse = h.verse;
            best.to = h.verse;
        }
    }
    if (score)
        *score = bestScore;
    return best;
}
