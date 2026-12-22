// What the program looks for in the words heard from the broadcast:
//  - spoken Bible references ("Евангелие от Иоанна, третья глава, шестнадцатый стих"),
//  - verses that are being read (found by their words, in any Bible of the program),
// The results are "hints" the operator can put on the screen with one click.
#ifndef VOICEMATCH_HPP
#define VOICEMATCH_HPP

#include <QList>
#include <QString>

struct SpokenRef
{
    int bookId = 0;      // as in the BibleBooks table
    int chapter = 0;
    int verse = 0;       // 0 = the whole chapter (shown from verse 1)
    int to = 0;
};

// "третья глава" -> "3 глава", "двести сорок пять" -> "245" (Russian and Ukrainian)
QString spokenNumbersToDigits(const QString &text);

// References said aloud in the text (newest last)
QList<SpokenRef> findSpokenRefs(const QString &text);

// The verse being read, if the text matches one verse clearly; bookId 0 = none
// near: the verses shown or read just before (a following verse is preferred)
SpokenRef findReadVerse(const QString &text, double *score = nullptr, const SpokenRef &near = SpokenRef());

#endif // VOICEMATCH_HPP
