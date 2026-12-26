#include "../headers/knownsongs.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSqlQuery>
#include <QVariant>

namespace {

// "С-dur" and "а-moll" are often typed with Cyrillic letters
QChar latinNote(QChar c)
{
    switch (c.unicode())
    {
    case 0x0421: return QLatin1Char('C');   // С
    case 0x0441: return QLatin1Char('c');   // с
    case 0x0410: return QLatin1Char('A');   // А
    case 0x0430: return QLatin1Char('a');   // а
    case 0x0412: return QLatin1Char('B');   // В
    case 0x0432: return QLatin1Char('b');
    case 0x0415: return QLatin1Char('E');   // Е
    case 0x0435: return QLatin1Char('e');
    case 0x0456: return QLatin1Char('i');   // і
    default: return c;
    }
}

const QRegularExpression &keyRe()
{
    static const QRegularExpression re(QStringLiteral(
        "(?:^|(?<=[\\s.,;(]))([A-Ha-hСсАаВвЕе](?:[iі]s|e?s)?)\\s*-\\s*(dur|moll)"),
        QRegularExpression::CaseInsensitiveOption);
    return re;
}

QString cleanTitle(QString t)
{
    t.replace(QChar(0x00A0), QLatin1Char(' '));
    t = t.simplified();
    while (!t.isEmpty() && (t.startsWith(QLatin1Char('.')) || t.startsWith(QLatin1Char(',')) || t.startsWith(QLatin1Char(';'))))
        t = t.mid(1).trimmed();
    while (!t.isEmpty() && (t.endsWith(QLatin1Char('.')) || t.endsWith(QLatin1Char(',')) || t.endsWith(QLatin1Char('-'))))
        t.chop(1);
    return t.trimmed();
}

// Cyrillic words written with a Latin "i" (побiлiла) count as Ukrainian
QString fixLatinI(const QString &s)
{
    QString out = s;
    for (int i = 0; i < out.size(); ++i)
    {
        if (out.at(i) != QLatin1Char('i') && out.at(i) != QLatin1Char('I'))
            continue;
        const bool before = i > 0 && out.at(i - 1).script() == QChar::Script_Cyrillic;
        const bool after = i + 1 < out.size() && out.at(i + 1).script() == QChar::Script_Cyrillic;
        if (before || after)
            out[i] = out.at(i) == QLatin1Char('i') ? QChar(0x0456) : QChar(0x0406);
    }
    return out;
}

enum Lang { Neutral, Ukrainian, Russian, German };

Lang langOf(const QString &t)
{
    int latin = 0, cyr = 0;
    bool uk = false, ru = false;
    for (const QChar c : t)
    {
        if (!c.isLetter())
            continue;
        if (c.script() == QChar::Script_Latin)
            ++latin;
        else if (c.script() == QChar::Script_Cyrillic)
            ++cyr;
        const QChar l = c.toLower();
        if (l == QChar(0x0456) || l == QChar(0x0457) || l == QChar(0x0454) || l == QChar(0x0491))
            uk = true;   // і ї є ґ
        if (l == QChar(0x044B) || l == QChar(0x044D) || l == QChar(0x044A) || l == QChar(0x0451))
            ru = true;   // ы э ъ ё
    }
    if (latin > cyr)
        return German;
    if (uk && !ru)
        return Ukrainian;
    if (ru && !uk)
        return Russian;
    return Neutral;
}

struct Parser
{
    QList<KnownGroup> groups;
    QString section;
    int open = -1;            // the group that the next lines can still belong to
    bool openHasPv = false;

    void close() { open = -1; openHasPv = false; }

    int newGroup()
    {
        KnownGroup g;
        g.id = groups.size();
        g.section = section;
        groups.append(g);
        open = g.id;
        openHasPv = false;
        return open;
    }

    void addKey(int g, const QString &key)
    {
        if (g < 0 || key.isEmpty())
            return;
        QString &k = groups[g].key;
        if (k.isEmpty())
            k = key;
        else if (!k.contains(key))
            k += QStringLiteral(" / ") + key;
    }

    int firstNumber(int g, const QStringList &codes) const
    {
        for (const KnownEntry &e : groups.at(g).entries)
            if (codes.contains(e.code) && e.number > 0)
                return e.number;
        return 0;
    }

    void addGerman(int g, int number, const QString &title)
    {
        if (g < 0 || title.isEmpty())
            return;
        KnownEntry e;
        e.code = QStringLiteral("DE");
        e.number = number > 0 ? number : firstNumber(g, { QStringLiteral("ПС"), QStringLiteral("Ц") });
        e.title = title;
        groups[g].entries.append(e);
    }

    // one line, or the rest of a line after a key ("C-durSegne und behüte")
    void line(QString s, bool checkbox, bool rest)
    {
        s = cleanTitle(fixLatinI(s));
        if (s.isEmpty())
            return;

        // the key (and what follows it, handled as another line of the same song)
        QString key, after;
        QRegularExpressionMatch m = keyRe().match(s);
        if (m.hasMatch())
        {
            QString note = m.captured(1);
            for (int i = 0; i < note.size(); ++i)
                note[i] = latinNote(note.at(i));
            note = note.left(1) + note.mid(1).toLower();
            key = note + QLatin1Char('-') + m.captured(2).toLower();
            after = s.mid(m.capturedEnd());
            s = cleanTitle(s.left(m.capturedStart()));
            // a second key right after ("a-moll, As-dur")
            QRegularExpressionMatch m2 = keyRe().match(after.trimmed().remove(QRegularExpression(QStringLiteral("^[,;/]\\s*"))));
            if (m2.hasMatch() && m2.capturedStart() == 0)
            {
                QString n2 = m2.captured(1);
                for (int i = 0; i < n2.size(); ++i)
                    n2[i] = latinNote(n2.at(i));
                key += QStringLiteral(" / ") + n2.left(1) + n2.mid(1).toLower() + QLatin1Char('-') + m2.captured(2).toLower();
                after = after.trimmed().remove(QRegularExpression(QStringLiteral("^[,;/]\\s*"))).mid(m2.capturedEnd());
            }
        }

        static const QRegularExpression codeRe(QStringLiteral("^(Ц|РЗ)\\s*(\\d{1,4})\\.?\\s*(.*)$"));
        static const QRegularExpression numRe(QStringLiteral("^(\\d{1,4})\\.?\\s+(.*)$"));
        int target = -1;

        if (s.isEmpty())
        {
            // only a key (on its own line): for the song above
            target = open >= 0 ? open : groups.size() - 1;
            addKey(target, key);
        }
        else if (QRegularExpressionMatch c = codeRe.match(s); c.hasMatch())
        {
            target = newGroup();
            KnownEntry e;
            e.code = c.captured(1);
            e.number = c.captured(2).toInt();
            e.title = cleanTitle(c.captured(3));
            groups[target].entries.append(e);
            addKey(target, key);
        }
        else if (QRegularExpressionMatch n = numRe.match(s); n.hasMatch())
        {
            const int number = n.captured(1).toInt();
            const QString title = cleanTitle(n.captured(2));
            const Lang lang = langOf(title);
            if (checkbox)
            {
                // a song only in ПВ
                close();
                target = newGroup();
                KnownEntry e;
                e.code = QStringLiteral("ПВ");
                e.number = number;
                e.title = title;
                e.onlyHere = true;
                groups[target].entries.append(e);
                addKey(target, key);
            }
            else if (lang == German)
            {
                if (rest && open >= 0)
                    target = open;                       // "... g-moll  9 Durch deine Gnade"
                else
                {
                    target = newGroup();
                    KnownEntry e;
                    e.code = QStringLiteral("ПС");
                    e.number = number;          // the German book is numbered like ПС; the ПС title is unknown here
                    groups[target].entries.append(e);
                }
                addGerman(target, number, title);
                addKey(target, key);
            }
            else if (open >= 0 && !openHasPv
                     && (lang == Russian || (lang == Neutral && key.isEmpty())))
            {
                // the same song in ПВ (the line under the ПС one)
                target = open;
                KnownEntry e;
                e.code = QStringLiteral("ПВ");
                e.number = number;
                e.title = title;
                groups[target].entries.append(e);
                openHasPv = true;
                addKey(target, key);
            }
            else
            {
                target = newGroup();
                KnownEntry e;
                e.code = lang == Russian ? QStringLiteral("ПВ") : QStringLiteral("ПС");
                e.number = number;
                e.title = title;
                groups[target].entries.append(e);
                if (lang == Russian)
                    openHasPv = true;
                addKey(target, key);
            }
        }
        else
        {
            const Lang lang = langOf(s);
            if (lang == German)
            {
                target = open >= 0 ? open : -1;
                addGerman(target, 0, s);
                addKey(target, key);
            }
            else if (open >= 0 && !openHasPv && !checkbox)
            {
                // the ПВ title without a number
                target = open;
                KnownEntry e;
                e.code = QStringLiteral("ПВ");
                e.title = s;
                groups[target].entries.append(e);
                openHasPv = true;
                addKey(target, key);
            }
            else
            {
                section = s;     // a heading: "Молитовні", "Різдво Христово"
                close();
            }
        }

        if (!after.trimmed().isEmpty())
            line(after, false, true);
        if (checkbox)
            close();
    }
};

} // namespace

QString KnownGroup::title() const
{
    for (const KnownEntry &e : entries)
        if (!e.title.isEmpty())
            return e.title;
    return QString();
}

QList<KnownGroup> parseKnownSongs(const QString &text)
{
    Parser p;
    static const QRegularExpression box(QStringLiteral("^(?:-\\s*\\[[ xX]?\\]|[◦•●○🔘]|-\\s)\\s*"));
    const QStringList lines = QString(text).replace(QLatin1Char('\r'), QLatin1Char('\n')).split(QLatin1Char('\n'));
    for (QString l : lines)
    {
        l = l.trimmed();
        bool checkbox = false;
        QRegularExpressionMatch m = box.match(l);
        if (m.hasMatch())
        {
            checkbox = true;
            l = l.mid(m.capturedEnd());
        }
        if (l.trimmed().isEmpty())
        {
            p.close();
            continue;
        }
        p.line(l, checkbox, false);
    }
    // groups without any song (a stray key) are dropped
    QList<KnownGroup> out;
    for (KnownGroup g : std::as_const(p.groups))
    {
        if (g.entries.isEmpty())
            continue;
        g.id = out.size();
        out.append(g);
    }
    return out;
}

// ---------------------------------------------------------------------------

KnownSongs &KnownSongs::instance()
{
    static KnownSongs k;
    return k;
}

static void ensureTable()
{
    QSqlQuery q;
    q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS KnownSongsList (id INTEGER PRIMARY KEY, list TEXT, mapping TEXT, updated TEXT)"));
}

void KnownSongs::load()
{
    ensureTable();
    QSqlQuery q;
    m_text.clear();
    m_mapping.clear();
    if (q.exec(QStringLiteral("SELECT list, mapping FROM KnownSongsList WHERE id = 1")) && q.next())
    {
        m_text = q.value(0).toString();
        const QJsonObject o = QJsonDocument::fromJson(q.value(1).toString().toUtf8()).object();
        for (auto it = o.begin(); it != o.end(); ++it)
            m_mapping.insert(it.key(), it.value().toString());
    }
    rebuild();
}

bool KnownSongs::save(const QString &text, const QMap<QString, QString> &mapping)
{
    ensureTable();
    QJsonObject o;
    for (auto it = mapping.cbegin(); it != mapping.cend(); ++it)
        o.insert(it.key(), it.value());
    QSqlQuery q;
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO KnownSongsList (id, list, mapping, updated) VALUES (1, ?, ?, datetime('now'))"));
    q.addBindValue(text);
    q.addBindValue(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
    if (!q.exec())
        return false;
    m_text = text;
    m_mapping = mapping;
    rebuild();
    return true;
}

static QString normTitle(QString s)
{
    s = s.toLower();
    s.replace(QChar(0x0451), QChar(0x0435));
    s.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")), QStringLiteral(" "));
    return s.simplified();
}

// a song given only by its title ("Господь! Душа внимать" under ПС 2): find its number by the title
void resolveKnownTitles(QList<KnownGroup> &groups, const QMap<QString, QString> &mapping)
{
    QHash<QString, QList<QPair<int, QString>>> titles;   // songbook id -> (number, normalized title)
    for (KnownGroup &g : groups)
        for (KnownEntry &e : g.entries)
        {
            if (e.number > 0 || e.title.isEmpty())
                continue;
            const QString book = mapping.value(e.code);
            if (book.isEmpty())
                continue;
            if (!titles.contains(book))
            {
                QList<QPair<int, QString>> list;
                QSqlQuery q;
                q.prepare(QStringLiteral("SELECT number, title FROM Songs WHERE songbook_id = ?"));
                q.addBindValue(book);
                if (q.exec())
                    while (q.next())
                        list << qMakePair(q.value(0).toInt(), normTitle(q.value(1).toString()));
                titles.insert(book, list);
            }
            const QString want = normTitle(e.title);
            if (want.size() < 6)
                continue;
            for (const auto &t : titles.value(book))
                if (t.second.size() >= 6 && (t.second == want || t.second.startsWith(want) || want.startsWith(t.second)))
                {
                    e.number = t.first;
                    break;
                }
        }
}

void KnownSongs::rebuild()
{
    m_groups = parseKnownSongs(m_text);
    m_index.clear();
    resolveKnownTitles(m_groups, m_mapping);
    for (int i = 0; i < m_groups.size(); ++i)
        for (const KnownEntry &e : m_groups.at(i).entries)
        {
            const QString book = m_mapping.value(e.code);
            if (book.isEmpty() || e.number <= 0)
                continue;
            const QString k = book + QLatin1Char(':') + QString::number(e.number);
            if (!m_index.contains(k))
                m_index.insert(k, i);
        }
    ++m_revision;
}

const KnownGroup *KnownSongs::find(const QString &songbookId, int number) const
{
    auto it = m_index.constFind(songbookId + QLatin1Char(':') + QString::number(number));
    return it == m_index.cend() ? nullptr : &m_groups.at(it.value());
}

QString KnownSongs::refs(const KnownGroup &g)
{
    QStringList parts;
    for (const char *code : { "ПС", "ПВ", "Ц", "РЗ" })
        for (const KnownEntry &e : g.entries)
            if (e.code == QString::fromUtf8(code) && e.number > 0)
                parts << e.code + QLatin1Char(' ') + QString::number(e.number);
    for (const KnownEntry &e : g.entries)
        if (e.code == QLatin1String("DE"))
            parts << QStringLiteral("DE: ") + e.title;
    parts.removeDuplicates();
    return parts.join(QStringLiteral(" · "));
}

QStringList KnownSongs::codesOf(const QList<KnownGroup> &groups)
{
    QStringList order = { QStringLiteral("ПС"), QStringLiteral("ПВ"), QStringLiteral("DE"), QStringLiteral("Ц"), QStringLiteral("РЗ") };
    QStringList out;
    for (const QString &c : order)
        for (const KnownGroup &g : groups)
        {
            bool has = false;
            for (const KnownEntry &e : g.entries)
                if (e.code == c && e.number > 0)
                    has = true;
            if (has)
            {
                out << c;
                break;
            }
        }
    return out;
}

QString KnownSongs::guessCode(const QString &songbookName)
{
    const QString n = songbookName.toLower();
    if (n.contains(QStringLiteral("возрожд")) || n.contains(QStringLiteral("відродж")))
        return QStringLiteral("ПВ");
    if (n.contains(QStringLiteral("спасен")) || n.contains(QStringLiteral("спасенн")))
        return QStringLiteral("ПС");
    if (n.contains(QStringLiteral("різдв")) || n.contains(QStringLiteral("зустріч")) || n.contains(QStringLiteral("рождеств")))
        return QStringLiteral("РЗ");
    if (n.contains(QStringLiteral("церков")))
        return QStringLiteral("Ц");
    if (n.contains(QStringLiteral("deutsch")) || n.contains(QStringLiteral("lieder")) || n.contains(QStringLiteral("німец"))
        || n.contains(QStringLiteral("немец")) || n.contains(QStringLiteral("gemeinde")))
        return QStringLiteral("DE");
    return QString();
}
