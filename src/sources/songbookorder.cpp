#include "../headers/songbookorder.hpp"

#include <QSqlQuery>
#include <QVariant>

QStringList spSongbookOrder()
{
    QSqlQuery q;
    if (q.exec(QStringLiteral("SELECT sets FROM Settings WHERE type = 'songbookOrder'")) && q.next())
        return q.value(0).toString().split(QLatin1Char(','), Qt::SkipEmptyParts);
    return QStringList();
}

void spSetSongbookOrder(const QStringList &ids)
{
    QSqlQuery q;
    q.exec(QStringLiteral("DELETE FROM Settings WHERE type = 'songbookOrder'"));
    q.prepare(QStringLiteral("INSERT INTO Settings (type, sets) VALUES ('songbookOrder', ?)"));
    q.addBindValue(ids.join(QLatin1Char(',')));
    q.exec();
}

int spSongbookRank(const QString &id, const QStringList &order, int fallback)
{
    const int i = order.indexOf(id);
    return i >= 0 ? i : 100000 + fallback;
}
