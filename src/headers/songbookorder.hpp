// The order of the songbooks, chosen in Database management (Up / Down).
// Stored in the database (Settings table, type "songbookOrder") as a list of songbook ids,
// so it travels with the songs. Songbooks not in the list come after, in their old order.
#ifndef SONGBOOKORDER_HPP
#define SONGBOOKORDER_HPP

#include <QStringList>

QStringList spSongbookOrder();
void spSetSongbookOrder(const QStringList &ids);
// Position of a songbook in the chosen order (smaller = higher in the list).
int spSongbookRank(const QString &id, const QStringList &order, int fallback);

#endif // SONGBOOKORDER_HPP
