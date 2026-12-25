// "Smart" Bible search: finds a verse from a few remembered words, even when some are misheard,
// in another order, with other endings, or read from another translation (e.g. Ukrainian while the
// operator's Bible is Russian). All Bibles in the database are searched; the caller shows the verse
// in the operator's Bible.
#ifndef BIBLESMARTSEARCH_HPP
#define BIBLESMARTSEARCH_HPP

#include <QList>
#include <QString>
#include <QStringList>

struct SmartBibleHit
{
    int book = 0;
    int chapter = 0;
    int verse = 0;
    double score = 0;    // higher = better
    int matched = 0;     // how many of the searched words were found
    int words = 0;       // how many words were searched
    int end = -1;        // read search: the last heard word that matched this verse
};

// onlyBook / onlyChapter: 0 = everywhere
QList<SmartBibleHit> smartBibleSearch(const QString &query, int max = 40, int onlyBook = 0, int onlyChapter = 0);

// The word beginnings the search looks for (for highlighting), e.g. "возлюбил мир" -> {"возлюб", "мир"}
QStringList smartBibleStems(const QString &query);

// For words heard while a passage is read aloud (with recognition mistakes, across verse ends):
// verses whose words come in the same order in what was heard, rare words counting more.
QList<SmartBibleHit> smartBibleReadSearch(const QString &heard, int max = 8);

// While a chapter is being read: has the beginning of one of the next verses (after "verse",
// up to "ahead" verses on) just been heard? Returns that verse number, or 0.
int smartBibleFollow(const QString &heard, int book, int chapter, int verse, int ahead = 3);

// Text in the form the search compares: lower case, "ё" = "е", no punctuation or apostrophes.
QString smartBibleNormalize(const QString &text);

#endif // BIBLESMARTSEARCH_HPP
