#include "../headers/songbookorder.hpp"

#include <QSqlQuery>
#include <QVariant>

QStringList spItemOrder(const QString &type)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT sets FROM Settings WHERE type = ?"));
    q.addBindValue(type);
    if (q.exec() && q.next())
        return q.value(0).toString().split(QLatin1Char(','), Qt::SkipEmptyParts);
    return QStringList();
}

void spSetItemOrder(const QString &type, const QStringList &ids)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("DELETE FROM Settings WHERE type = ?"));
    q.addBindValue(type);
    q.exec();
    q.prepare(QStringLiteral("INSERT INTO Settings (type, sets) VALUES (?, ?)"));
    q.addBindValue(type);
    q.addBindValue(ids.join(QLatin1Char(',')));
    q.exec();
}

QStringList spSongbookOrder()
{
    return spItemOrder(QStringLiteral("songbookOrder"));
}

void spSetSongbookOrder(const QStringList &ids)
{
    spSetItemOrder(QStringLiteral("songbookOrder"), ids);
}

int spSongbookRank(const QString &id, const QStringList &order, int fallback)
{
    const int i = order.indexOf(id);
    return i >= 0 ? i : 100000 + fallback;
}
