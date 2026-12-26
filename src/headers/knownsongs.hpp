// "Our songs": the church's list of songs that are known and sung here (a shared note),
// with keys, sections and the same song in the different songbooks.
//
// Lines of the list, as the church keeps it:
//   Молитовні                                   a section
//   26 Отче Небесний, Боже могутній  d-moll     ПС (Пісні Спасенних) number, title, key
//   29 Я слышу голос Твой                       the same song in ПВ (Песнь Возрождения)
//   Bleibend ist deine Treu                     the German title (DE, numbered like ПС)
//   - [ ] 30 Не пройди, Иисус, меня  G-dur      a song only in ПВ (a checkbox in the note)
//   Ц 9 ... / РЗ 1 ...                          Церковні, Різдвяна зустріч

#ifndef KNOWNSONGS_HPP
#define KNOWNSONGS_HPP

#include <QHash>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

struct KnownEntry
{
    QString code;          // ПС, ПВ, DE, Ц, РЗ
    int number = 0;        // 0: the list gives no number
    QString title;
    bool onlyHere = false; // a ПВ song that is in no other songbook
};

struct KnownGroup
{
    int id = -1;
    QString section;
    QString key;           // "e-moll", "a-moll / As-dur"
    QList<KnownEntry> entries;
    QString title() const; // the first title (for lists)
};

void resolveKnownTitles(QList<KnownGroup> &groups, const QMap<QString, QString> &mapping);
QList<KnownGroup> parseKnownSongs(const QString &text);

class KnownSongs
{
public:
    static KnownSongs &instance();

    // the list text and which songbook of the program each code means (code -> songbook id)
    void load();
    bool save(const QString &text, const QMap<QString, QString> &mapping);
    QString text() const { return m_text; }
    QMap<QString, QString> mapping() const { return m_mapping; }
    bool isEmpty() const { return m_groups.isEmpty(); }
    int revision() const { return m_revision; }

    const QList<KnownGroup> &groups() const { return m_groups; }
    const KnownGroup *find(const QString &songbookId, int number) const;
    // "ПС 93 · ПВ 658 · DE: Du, mein heil'ger Gott"
    static QString refs(const KnownGroup &g);
    // the codes the list uses, in the usual order
    static QStringList codesOf(const QList<KnownGroup> &groups);
    // a songbook name that looks like one of the codes ("Песнь возрождения" -> ПВ)
    static QString guessCode(const QString &songbookName);
    // the songbook and number in the program for an entry ("" if that songbook is not chosen)
    QString songbookFor(const QString &code) const { return m_mapping.value(code); }

private:
    void rebuild();
    QString m_text;
    QMap<QString, QString> m_mapping;
    QList<KnownGroup> m_groups;
    QHash<QString, int> m_index;   // "songbookId:number" -> group index
    int m_revision = 0;
};

#endif // KNOWNSONGS_HPP
