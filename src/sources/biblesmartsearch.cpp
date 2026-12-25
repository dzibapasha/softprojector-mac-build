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

// ---------------------------------------------------------------------------
// Read-aloud search
// ---------------------------------------------------------------------------
namespace {

struct ReadIndex
{
    QString key;                       // same Bibles as g_index
    QHash<QString, int> ids;           // word key -> id
    QVector<int> df;                   // id -> in how many verses
    QVector<QVector<int>> verseKeys;   // verse -> word keys in order
    QVector<QVector<int>> postings;    // id -> verses
    QHash<qint64, QVector<int>> places; // book/chapter/verse -> verses (one per Bible)
};
ReadIndex g_read;

// the first five letters of a word: what speech recognition usually gets right
QString readKey(const QString &w)
{
    return w.left(5);
}

bool readWord(const QString &w)
{
    return w.size() >= 3 && !stopWords().contains(w);
}

void ensureReadIndex()
{
    ensureIndex();
    if (g_read.key == g_indexKey && !g_read.verseKeys.isEmpty())
        return;
    g_read = ReadIndex();
    g_read.key = g_indexKey;
    g_read.verseKeys.resize(g_index.size());
    for (int i = 0; i < g_index.size(); ++i)
    {
        QVector<int> keys;
        QSet<int> seen;
        const QStringList words = g_index.at(i).text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        for (const QString &w : words)
        {
            if (!readWord(w))
                continue;
            const QString k = readKey(w);
            auto it = g_read.ids.find(k);
            int id;
            if (it == g_read.ids.end())
            {
                id = g_read.df.size();
                g_read.ids.insert(k, id);
                g_read.df.append(0);
                g_read.postings.append(QVector<int>());
            }
            else
                id = it.value();
            keys.append(id);
            if (!seen.contains(id))
            {
                seen.insert(id);
                ++g_read.df[id];
                g_read.postings[id].append(i);
            }
        }
        g_read.verseKeys[i] = keys;
        const IndexedVerse &iv = g_index.at(i);
        g_read.places[qint64(iv.book) * 1000000 + iv.chapter * 1000 + iv.verse].append(i);
    }
}

} // namespace

QList<SmartBibleHit> smartBibleReadSearch(const QString &heard, int max)
{
    QList<SmartBibleHit> out;
    ensureReadIndex();
    if (g_index.isEmpty())
        return out;
    const double total = g_index.size();

    // the heard words as keys (unknown words stay as gaps: they simply match nothing)
    QVector<int> h;
    const QStringList words = smartBibleNormalize(heard).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &w : words)
        if (readWord(w))
            h.append(g_read.ids.value(readKey(w), -1));
    if (h.size() < 4)
        return out;
    auto weight = [&](int id) { return std::log(1.0 + total / (1.0 + g_read.df.at(id))); };

    // 1. verses that have several of the heard words
    QHash<int, int> count;
    QSet<int> distinct;
    for (int id : std::as_const(h))
        if (id >= 0)
            distinct.insert(id);
    for (int id : std::as_const(distinct))
    {
        if (g_read.df.at(id) > total / 8)
            continue;          // in every eighth verse: says nothing
        for (int v : g_read.postings.at(id))
            ++count[v];
    }
    QVector<QPair<int, int>> cands;
    for (auto it = count.cbegin(); it != count.cend(); ++it)
        if (it.value() >= 3)
            cands.append(qMakePair(it.value(), it.key()));
    std::sort(cands.begin(), cands.end(), [](const QPair<int, int> &a, const QPair<int, int> &b) { return a.first > b.first; });
    if (cands.size() > 300)
        cands.resize(300);

    // 2. the words in the same order (a weighted longest common run, gaps allowed)
    QHash<qint64, SmartBibleHit> best;
    const int n = h.size();
    for (const auto &c : std::as_const(cands))
    {
        const QVector<int> &vk = g_read.verseKeys.at(c.second);
        const int m = vk.size();
        if (m == 0)
            continue;
        // dp[i][j]: best weight using heard[0..i) and verse[0..j); also remember the matched count and last heard word
        QVector<double> dp((n + 1) * (m + 1), 0.0);
        QVector<int> cnt((n + 1) * (m + 1), 0);
        QVector<int> last((n + 1) * (m + 1), -1);
        auto at = [m](int i, int j) { return i * (m + 1) + j; };
        for (int i = 1; i <= n; ++i)
            for (int j = 1; j <= m; ++j)
            {
                int k = at(i - 1, j);
                if (dp.at(at(i, j - 1)) > dp.at(k))
                    k = at(i, j - 1);
                dp[at(i, j)] = dp.at(k);
                cnt[at(i, j)] = cnt.at(k);
                last[at(i, j)] = last.at(k);
                if (h.at(i - 1) >= 0 && h.at(i - 1) == vk.at(j - 1))
                {
                    const double d = dp.at(at(i - 1, j - 1)) + weight(vk.at(j - 1));
                    if (d > dp.at(at(i, j)))
                    {
                        dp[at(i, j)] = d;
                        cnt[at(i, j)] = cnt.at(at(i - 1, j - 1)) + 1;
                        last[at(i, j)] = i - 1;
                    }
                }
            }
        const double wsum = dp.at(at(n, m));
        const int matched = cnt.at(at(n, m));
        if (matched < 4)
            continue;
        // how much of the verse was heard (a verse is often heard only in part, at a window edge)
        double verseWeight = 0;
        for (int id : vk)
            verseWeight += weight(id);
        const double cover = verseWeight > 0 ? wsum / verseWeight : 0;
        const IndexedVerse &v = g_index.at(c.second);
        SmartBibleHit hit;
        hit.book = v.book;
        hit.chapter = v.chapter;
        hit.verse = v.verse;
        hit.matched = matched;
        hit.words = m;
        hit.score = wsum * (0.6 + 0.4 * qMin(1.0, cover));
        hit.end = last.at(at(n, m));
        const qint64 key = qint64(v.book) * 1000000 + v.chapter * 1000 + v.verse;
        auto it = best.find(key);
        if (it == best.end() || it->score < hit.score)
            best.insert(key, hit);
    }
    out = best.values();
    std::sort(out.begin(), out.end(), [](const SmartBibleHit &a, const SmartBibleHit &b) { return a.score > b.score; });
    if (out.size() > max)
        out = out.mid(0, max);
    return out;
}

int smartBibleFollow(const QString &heard, int book, int chapter, int verse, int ahead)
{
    ensureReadIndex();
    if (g_index.isEmpty() || book <= 0)
        return 0;
    const double total = g_index.size();
    QVector<int> h;
    const QStringList words = smartBibleNormalize(heard).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &w : words)
        if (readWord(w))
            h.append(g_read.ids.value(readKey(w), -1));
    // only the newest words: where the reader is now
    if (h.size() > 14)
        h = h.mid(h.size() - 14);
    if (h.size() < 3)
        return 0;
    static const double minNew = qEnvironmentVariableIsSet("SP_FOLLOW_W") ? qEnvironmentVariable("SP_FOLLOW_W").toDouble() : 6.0;
    auto weight = [&](int id) { return std::log(1.0 + total / (1.0 + g_read.df.at(id))); };
    const QVector<int> first = g_read.places.value(qint64(book) * 1000000 + chapter * 1000 + verse);
    int result = 0;
    double resultWeight = 0;
    // each Bible on its own: the reader reads one translation
    for (int t = 0; t < first.size(); ++t)
    {
        // the current verse and the next ones, one after another
        QVector<int> seq, owner;
        for (int k = verse; k <= verse + ahead; ++k)
        {
            const QVector<int> list = g_read.places.value(qint64(book) * 1000000 + chapter * 1000 + k);
            if (t >= list.size())
                break;
            for (int id : g_read.verseKeys.at(list.at(t)))
            {
                seq.append(id);
                owner.append(k);
            }
        }
        const int n = h.size(), m = seq.size();
        if (m == 0)
            continue;
        // f[j]: the most that the heard words can match within the first j words of those verses (in order)
        QVector<double> prev(m + 1, 0.0), cur(m + 1, 0.0);
        for (int i = 1; i <= n; ++i)
        {
            cur[0] = 0;
            for (int j = 1; j <= m; ++j)
            {
                double v = qMax(prev.at(j), cur.at(j - 1));
                if (h.at(i - 1) >= 0 && h.at(i - 1) == seq.at(j - 1))
                    v = qMax(v, prev.at(j - 1) + weight(seq.at(j - 1)));
                cur[j] = v;
            }
            std::swap(prev, cur);
        }
        const QVector<double> &f = prev;
        const double all = f.at(m);
        if (all <= 0)
            continue;
        // the reader is at the earliest place that already explains everything heard
        int j = 1;
        while (j < m && f.at(j) < all - 1e-9)
            ++j;
        const int k = owner.at(j - 1);
        if (k <= verse)
            continue;
        // how much was matched inside that verse: enough to be sure it has begun
        int startK = 0;
        while (startK < m && owner.at(startK) < k)
            ++startK;
        const double inNew = all - f.at(startK);
        if (inNew >= minNew && inNew > resultWeight)
        {
            result = k;
            resultWeight = inNew;
        }
    }
    return result;
}
