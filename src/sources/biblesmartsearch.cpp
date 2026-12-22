#include "../headers/biblesmartsearch.hpp"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QSqlQuery>
#include <QVector>
#include <algorithm>
#include <cmath>

namespace {

struct IndexedVerse
{
    int book;
    int chapter;
    int verse;
    QString text; // " word word word " (normalized, spaces around every word)
};

QVector<IndexedVerse> g_index;
QString g_indexKey; // which Bibles and how many verses were read

// Short words that say nothing about the verse (Russian and Ukrainian)
const QSet<QString> &stopWords()
{
    static const QSet<QString> s = {
        QStringLiteral("и"), QStringLiteral("в"), QStringLiteral("во"), QStringLiteral("на"), QStringLiteral("не"),
        QStringLiteral("а"), QStringLiteral("но"), QStringLiteral("что"), QStringLiteral("к"), QStringLiteral("ко"),
        QStringLiteral("с"), QStringLiteral("со"), QStringLiteral("по"), QStringLiteral("же"), QStringLiteral("ли"),
        QStringLiteral("бы"), QStringLiteral("о"), QStringLiteral("об"), QStringLiteral("от"), QStringLiteral("до"),
        QStringLiteral("из"), QStringLiteral("у"), QStringLiteral("за"), QStringLiteral("для"), QStringLiteral("как"),
        QStringLiteral("так"), QStringLiteral("это"), QStringLiteral("то"), QStringLiteral("или"), QStringLiteral("да"),
        QStringLiteral("ни"), QStringLiteral("я"), QStringLiteral("ты"), QStringLiteral("он"), QStringLiteral("она"),
        QStringLiteral("мы"), QStringLiteral("вы"), QStringLiteral("они"), QStringLiteral("его"), QStringLiteral("ее"),
        QStringLiteral("их"), QStringLiteral("все"), QStringLiteral("всё"),
        QStringLiteral("і"), QStringLiteral("й"), QStringLiteral("та"), QStringLiteral("що"), QStringLiteral("з"),
        QStringLiteral("із"), QStringLiteral("зі"), QStringLiteral("як"), QStringLiteral("це"), QStringLiteral("чи"),
        QStringLiteral("ти"), QStringLiteral("ми"), QStringLiteral("ви"), QStringLiteral("вони"), QStringLiteral("але"),
        QStringLiteral("бо"), QStringLiteral("її"), QStringLiteral("їх"), QStringLiteral("ж"), QStringLiteral("б")
    };
    return s;
}

QString stemOf(const QString &w)
{
    const int n = w.size();
    if (n <= 4)
        return w;
    if (n == 5)
        return w.left(4);
    if (n <= 7)
        return w.left(n - 2);
    return w.left(n - 3);
}

void ensureIndex()
{
    // Rebuilt when Bibles are added or removed or their size changes.
    QStringList key;
    QSqlQuery q;
    if (q.exec(QStringLiteral("SELECT bible_id, COUNT(*) FROM BibleVerse GROUP BY bible_id ORDER BY bible_id")))
        while (q.next())
            key << q.value(0).toString() + QLatin1Char(':') + q.value(1).toString();
    const QString k = key.join(QLatin1Char(','));
    if (k == g_indexKey && !g_index.isEmpty())
        return;
    g_index.clear();
    g_indexKey = k;
    QSqlQuery vq;
    if (!vq.exec(QStringLiteral("SELECT book, chapter, verse, verse_text FROM BibleVerse")))
        return;
    while (vq.next())
    {
        IndexedVerse v;
        v.book = vq.value(0).toInt();
        v.chapter = vq.value(1).toInt();
        v.verse = vq.value(2).toInt();
        v.text = QLatin1Char(' ') + smartBibleNormalize(vq.value(3).toString()) + QLatin1Char(' ');
        g_index.append(v);
    }
    g_index.squeeze();
}

// position right after the word that starts with stem at or after "from", or -1
int findWordStart(const QString &text, const QString &stem, int from = 0)
{
    const QString needle = QLatin1Char(' ') + stem;
    return text.indexOf(needle, from);
}

} // namespace

QString smartBibleNormalize(const QString &text)
{
    QString r = text.toLower();
    r.replace(QChar(0x0451), QChar(0x0435));            // ё -> е
    static const QRegularExpression apostrophes(QStringLiteral("['’ʼ`]"));
    r.remove(apostrophes);                              // п'ять -> пять
    static const QRegularExpression notWord(QStringLiteral("[^\\p{L}\\p{N}]+"), QRegularExpression::UseUnicodePropertiesOption);
    r.replace(notWord, QStringLiteral(" "));
    return r.simplified();
}

QStringList smartBibleStems(const QString &query)
{
    const QStringList words = smartBibleNormalize(query).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QStringList stems;
    for (const QString &w : words)
        if (!stopWords().contains(w))
            stems << stemOf(w);
    if (stems.isEmpty())
        for (const QString &w : words)
            stems << w; // only short words were typed: use them as they are
    stems.removeDuplicates();
    return stems;
}

QList<SmartBibleHit> smartBibleSearch(const QString &query, int max, int onlyBook, int onlyChapter)
{
    QList<SmartBibleHit> out;
    const QStringList stems = smartBibleStems(query);
    const int n = qMin(int(stems.size()), 16);
    if (n == 0)
        return out;
    ensureIndex();
    if (g_index.isEmpty())
        return out;

    // 1. which words each verse has (and how common every word is)
    struct Cand { int idx; quint32 mask; };
    QVector<Cand> cands;
    QVector<int> df(n, 0);
    for (int i = 0; i < g_index.size(); ++i)
    {
        const IndexedVerse &v = g_index.at(i);
        if (onlyBook && v.book != onlyBook)
            continue;
        if (onlyChapter && v.chapter != onlyChapter)
            continue;
        quint32 mask = 0;
        for (int t = 0; t < n; ++t)
        {
            if (findWordStart(v.text, stems.at(t)) >= 0)
            {
                mask |= (1u << t);
                ++df[t];
            }
        }
        if (mask)
            cands.append({ i, mask });
    }
    if (cands.isEmpty())
        return out;

    // 2. rare and long words count more
    const double total = g_index.size();
    QVector<double> w(n);
    double wsum = 0;
    for (int t = 0; t < n; ++t)
    {
        w[t] = std::log(1.0 + total / (1.0 + df[t])) * (0.6 + 0.1 * qMin(int(stems.at(t).size()), 8));
        wsum += w[t];
    }
    // at least half of the words must be there (one word may be misheard)
    const int need = n <= 2 ? 1 : (n + 1) / 2;

    QHash<qint64, SmartBibleHit> best; // one hit per place, from whichever translation matched best
    for (const Cand &c : std::as_const(cands))
    {
        int matched = 0;
        double s = 0;
        for (int t = 0; t < n; ++t)
            if (c.mask & (1u << t))
            {
                ++matched;
                s += w[t];
            }
        if (matched < need)
            continue;
        // words in the same order, one after another, count extra
        const IndexedVerse &v = g_index.at(c.idx);
        for (int t = 0; t + 1 < n; ++t)
        {
            if (((c.mask >> t) & 3u) != 3u)
                continue;
            int p = findWordStart(v.text, stems.at(t));
            while (p >= 0)
            {
                const int nextSpace = v.text.indexOf(QLatin1Char(' '), p + 1);
                if (nextSpace >= 0 && v.text.mid(nextSpace, stems.at(t + 1).size() + 1) == QLatin1Char(' ') + stems.at(t + 1))
                {
                    s += 0.5 * (w[t] + w[t + 1]);
                    break;
                }
                p = findWordStart(v.text, stems.at(t), p + 1);
            }
        }
        // a short verse that has all the words is a better answer than a long one
        s -= 0.002 * v.text.size();
        s /= (wsum > 0 ? wsum : 1);
        const qint64 key = qint64(v.book) * 1000000 + v.chapter * 1000 + v.verse;
        auto it = best.find(key);
        if (it == best.end() || it->score < s)
        {
            SmartBibleHit h;
            h.book = v.book;
            h.chapter = v.chapter;
            h.verse = v.verse;
            h.score = s;
            h.matched = matched;
            h.words = n;
            best.insert(key, h);
        }
    }
    out = best.values();
    std::sort(out.begin(), out.end(), [](const SmartBibleHit &a, const SmartBibleHit &b) {
        if (a.score != b.score)
            return a.score > b.score;
        if (a.book != b.book)
            return a.book < b.book;
        if (a.chapter != b.chapter)
            return a.chapter < b.chapter;
        return a.verse < b.verse;
    });
    if (out.size() > max)
        out = out.mid(0, max);
    return out;
}
