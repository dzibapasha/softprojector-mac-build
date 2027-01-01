// Shared songbook folder: see songsync.hpp.

#include "../headers/songsync.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSettings>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUuid>
#include <QVariant>
#include <cstdio>

namespace {

// the columns of a song, in the order of the .sps file
const QStringList kCols = {
    QStringLiteral("number"), QStringLiteral("title"), QStringLiteral("category"), QStringLiteral("tune"),
    QStringLiteral("words"), QStringLiteral("music"), QStringLiteral("song_text"), QStringLiteral("notes"),
    QStringLiteral("use_private"), QStringLiteral("alignment_v"), QStringLiteral("alignment_h"), QStringLiteral("color"),
    QStringLiteral("font"), QStringLiteral("info_color"), QStringLiteral("info_font"), QStringLiteral("ending_color"),
    QStringLiteral("ending_font"), QStringLiteral("use_background"), QStringLiteral("background_name"),
    QStringLiteral("background"), QStringLiteral("count"), QStringLiteral("date") };
// "count" and "date" (how often and when a song was shown) change at every service: not part of the fingerprint
const int kHashCols = 20;

QString colList() { return kCols.join(QStringLiteral(", ")); }

struct SongRow { QVariantList v; };

struct Book
{
    QString name;
    QString info;
    QList<SongRow> songs;
};

QString fingerprint(const Book &b)
{
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData(b.name.toUtf8());
    h.addData(QByteArrayView("\x1e", 1));
    h.addData(b.info.toUtf8());
    for (const SongRow &r : b.songs)
    {
        h.addData(QByteArrayView("\x1d", 1));
        for (int i = 0; i < kHashCols && i < r.v.size(); ++i)
        {
            const QVariant &x = r.v.at(i);
            if (x.typeId() == QMetaType::QByteArray)
                h.addData(QCryptographicHash::hash(x.toByteArray(), QCryptographicHash::Sha1).toHex());
            else
                h.addData(x.toString().toUtf8());
            h.addData(QByteArrayView("\x1f", 1));
        }
    }
    return QString::fromLatin1(h.result().toHex());
}

void readSongs(QSqlQuery &q, Book *b)
{
    while (q.next())
    {
        SongRow r;
        for (int i = 0; i < kCols.size(); ++i)
            r.v << q.value(i);
        b->songs << r;
    }
}

bool readLocal(const QString &id, Book *b)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT name, info FROM Songbooks WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec() || !q.next())
        return false;
    b->name = q.value(0).toString();
    b->info = q.value(1).toString();
    QSqlQuery s;
    s.prepare(QStringLiteral("SELECT %1 FROM Songs WHERE songbook_id = ? ORDER BY number, title, id").arg(colList()));
    s.addBindValue(id);
    if (!s.exec())
        return false;
    readSongs(s, b);
    return true;
}

struct RemoteFile
{
    QString path;
    QString uuid;      // empty: a file put into the folder by hand
    QString hash;
    Book book;
    QDateTime mtime;
};

bool readRemote(const QString &path, RemoteFile *rf)
{
    const QString conn = QStringLiteral("spsync_read");
    bool ok = false;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
        db.setDatabaseName(path);
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (db.open())
        {
            QSqlQuery q(db);
            if (q.exec(QStringLiteral("SELECT title, info FROM SongBook")) && q.next())
            {
                rf->book.name = q.value(0).toString();
                rf->book.info = q.value(1).toString();
                QSqlQuery s(db);
                if (s.exec(QStringLiteral("SELECT %1 FROM Songs ORDER BY number, title, rowid").arg(colList())))
                {
                    readSongs(s, &rf->book);
                    ok = true;
                }
                QSqlQuery u(db);
                if (u.exec(QStringLiteral("SELECT uuid FROM SyncInfo")) && u.next())
                    rf->uuid = u.value(0).toString();
            }
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(conn);
    if (ok)
    {
        rf->path = path;
        rf->hash = fingerprint(rf->book);
        rf->mtime = QFileInfo(path).lastModified();
    }
    return ok;
}

// Writes a songbook file next to its final place, then swaps it in, so the cloud app never
// copies a half-written file.
bool writeRemote(const Book &b, const QString &uuid, const QString &hash, const QString &path)
{
    const QString tmp = QFileInfo(path).absolutePath() + QStringLiteral("/.~sp-") + uuid + QStringLiteral(".tmp");
    QFile::remove(tmp);
    const QString conn = QStringLiteral("spsync_write");
    bool ok = false;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
        db.setDatabaseName(tmp);
        if (db.open())
        {
            QSqlQuery q(db);
            db.transaction();
            q.exec(QStringLiteral("PRAGMA user_version = 2"));
            q.exec(QStringLiteral("CREATE TABLE 'SongBook' ('title' TEXT, 'info' TEXT)"));
            q.exec(QStringLiteral("CREATE TABLE 'Songs' ('number' INTEGER, 'title' TEXT, 'category' INTEGER DEFAULT 0, "
                   "'tune' TEXT, 'words' TEXT, 'music' TEXT, 'song_text' TEXT, 'notes' TEXT, "
                   "'use_private' BOOL, 'alignment_v' INTEGER, 'alignment_h' INTEGER, 'color' INTEGER, 'font' TEXT, "
                   "'info_color' INTEGER, 'info_font' TEXT, 'ending_color' INTEGER, 'ending_font' TEXT, "
                   "'use_background' BOOL, 'background_name' TEXT, 'background' BLOB, 'count' INTEGER DEFAULT 0, 'date' TEXT)"));
            q.exec(QStringLiteral("CREATE TABLE 'SyncInfo' ('uuid' TEXT, 'hash' TEXT, 'saved_by' TEXT, 'saved_at' TEXT)"));
            q.prepare(QStringLiteral("INSERT INTO SongBook (title, info) VALUES (?, ?)"));
            q.addBindValue(b.name);
            q.addBindValue(b.info);
            q.exec();
            q.prepare(QStringLiteral("INSERT INTO SyncInfo (uuid, hash, saved_by, saved_at) VALUES (?, ?, ?, ?)"));
            q.addBindValue(uuid);
            q.addBindValue(hash);
            q.addBindValue(QSysInfo::machineHostName());
            q.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
            q.exec();
            QStringList marks;
            for (int i = 0; i < kCols.size(); ++i)
                marks << QStringLiteral("?");
            for (const SongRow &r : b.songs)
            {
                QSqlQuery s(db);
                s.prepare(QStringLiteral("INSERT INTO Songs (%1) VALUES (%2)").arg(colList(), marks.join(QLatin1Char(','))));
                for (const QVariant &v : r.v)
                    s.addBindValue(v);
                s.exec();
            }
            ok = db.commit();
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(conn);
    if (!ok)
    {
        QFile::remove(tmp);
        return false;
    }
    // rename() replaces the old file in one step
    if (std::rename(QFile::encodeName(tmp).constData(), QFile::encodeName(path).constData()) != 0)
    {
        QFile::remove(tmp);
        return false;
    }
    return true;
}

// Puts the songs of a songbook into the local database. The local "count" and "date" of a song
// (how often it was shown) are kept when the same song number and title exist here.
bool storeLocal(const QString &id, const Book &b)
{
    QHash<QString, QPair<QVariant, QVariant>> stats;
    {
        QSqlQuery q;
        q.prepare(QStringLiteral("SELECT number, title, count, date FROM Songs WHERE songbook_id = ?"));
        q.addBindValue(id);
        if (q.exec())
            while (q.next())
                stats.insert(q.value(0).toString() + QLatin1Char('\x1f') + q.value(1).toString(), qMakePair(q.value(2), q.value(3)));
    }
    QSqlDatabase db = QSqlDatabase::database();
    db.transaction();
    QSqlQuery q;
    q.prepare(QStringLiteral("DELETE FROM Songs WHERE songbook_id = ?"));
    q.addBindValue(id);
    q.exec();
    q.prepare(QStringLiteral("UPDATE Songbooks SET name = ?, info = ? WHERE id = ?"));
    q.addBindValue(b.name);
    q.addBindValue(b.info);
    q.addBindValue(id);
    q.exec();
    QStringList marks;
    for (int i = 0; i <= kCols.size(); ++i)
        marks << QStringLiteral("?");
    for (const SongRow &r : b.songs)
    {
        QVariantList v = r.v;
        const QString key = v.at(0).toString() + QLatin1Char('\x1f') + v.at(1).toString();
        if (stats.contains(key))
        {
            v[20] = stats.value(key).first;
            v[21] = stats.value(key).second;
        }
        QSqlQuery s;
        s.prepare(QStringLiteral("INSERT INTO Songs (songbook_id, %1) VALUES (%2)").arg(colList(), marks.join(QLatin1Char(','))));
        s.addBindValue(id);
        for (const QVariant &x : v)
            s.addBindValue(x);
        s.exec();
    }
    return db.commit();
}

QString importLocal(const Book &b)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("INSERT INTO Songbooks (name, info) VALUES (?, ?)"));
    q.addBindValue(b.name);
    q.addBindValue(b.info);
    if (!q.exec())
        return QString();
    const QString id = q.lastInsertId().toString();
    storeLocal(id, b);
    return id;
}

QString safeFileName(QString name)
{
    static const QString bad = QStringLiteral("/\\:*?\"<>|");
    for (QChar &c : name)
        if (bad.contains(c) || c.unicode() < 32)
            c = QLatin1Char('-');
    name = name.simplified();
    if (name.startsWith(QLatin1Char('.')))
        name.remove(0, 1);
    if (name.isEmpty())
        name = QStringLiteral("songbook");
    return name.left(100);
}

QString backupDir()
{
#ifdef Q_OS_MAC
    return QDir::homePath() + QStringLiteral("/Library/Application Support/SoftProjector/backups");
#else
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/backups");
#endif
}

void backupDatabase()
{
    const QString dbPath = QSqlDatabase::database().databaseName();
    if (dbPath.isEmpty() || !QFileInfo::exists(dbPath))
        return;
    QDir().mkpath(backupDir());
    QFile::copy(dbPath, backupDir() + QStringLiteral("/spData-sync-")
                + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")) + QStringLiteral(".sqlite"));
    // keep the 10 newest copies made before syncing
    QDir d(backupDir());
    const QFileInfoList list = d.entryInfoList(QStringList() << QStringLiteral("spData-sync-*.sqlite"), QDir::Files, QDir::Time);
    for (int i = 10; i < list.size(); ++i)
        QFile::remove(list.at(i).absoluteFilePath());
}

// what this computer remembers about every shared songbook
struct Entry
{
    QString local;     // songbook id in this database
    QString hash;      // fingerprint last exchanged with the folder
    bool detached = false;
};

QHash<QString, Entry> loadMap()
{
    QHash<QString, Entry> map;
    QSqlQuery q;
    if (q.exec(QStringLiteral("SELECT sets FROM Settings WHERE type = 'songSync'")) && q.next())
    {
        const QJsonObject books = QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object().value(QStringLiteral("books")).toObject();
        for (auto it = books.begin(); it != books.end(); ++it)
        {
            const QJsonObject o = it.value().toObject();
            Entry e;
            e.local = o.value(QStringLiteral("local")).toString();
            e.hash = o.value(QStringLiteral("hash")).toString();
            e.detached = o.value(QStringLiteral("detached")).toBool();
            map.insert(it.key(), e);
        }
    }
    return map;
}

void saveMap(const QHash<QString, Entry> &map)
{
    QJsonObject books;
    for (auto it = map.begin(); it != map.end(); ++it)
    {
        QJsonObject o;
        o.insert(QStringLiteral("local"), it.value().local);
        o.insert(QStringLiteral("hash"), it.value().hash);
        if (it.value().detached)
            o.insert(QStringLiteral("detached"), true);
        books.insert(it.key(), o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("books"), books);
    QSqlQuery q;
    q.exec(QStringLiteral("DELETE FROM Settings WHERE type = 'songSync'"));
    q.prepare(QStringLiteral("INSERT INTO Settings (type, sets) VALUES ('songSync', ?)"));
    q.addBindValue(QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
    q.exec();
}

} // namespace

SongSync::SongSync(QObject *parent) : QObject(parent)
{
}

// The build server starts the program for its tests on the same Mac as the real program. Such a test
// run must never touch the shared folder, or its test songbook ends up on every church computer.
static bool isTestRun()
{
    return qEnvironmentVariableIsSet("SOFTPROJECTOR_TEST_ISOLATED")
        || qEnvironmentVariableIsSet("SOFTPROJECTOR_REMOTE_TEST_PIN")
        || qEnvironmentVariableIsSet("SOFTPROJECTOR_VOICE_TEST_WAV")
        || qEnvironmentVariableIsSet("SOFTPROJECTOR_UPDATE_TEST");
}

QString SongSync::folder()
{
    if (isTestRun())
        return QString();
    return QSettings(QStringLiteral("SoftProjector"), QStringLiteral("Sync")).value(QStringLiteral("folder")).toString();
}

void SongSync::setFolder(const QString &dir)
{
    if (isTestRun())
        return;
    QSettings(QStringLiteral("SoftProjector"), QStringLiteral("Sync")).setValue(QStringLiteral("folder"), dir);
}

QString SongSync::localHash(const QString &songbookId)
{
    Book b;
    if (!readLocal(songbookId, &b))
        return QString();
    return fingerprint(b);
}

SongSync::Result SongSync::sync(bool applyIncoming, const Resolver &resolver)
{
    Result res;
    const QString dir = folder();
    if (dir.isEmpty() || !QFileInfo(dir).isDir())
    {
        res.ok = false;
        res.error = QStringLiteral("folder");
        return res;
    }

    // ---- what is in the folder
    QHash<QString, RemoteFile> remote;      // by uuid
    QList<RemoteFile> loose;                // files without SyncInfo
    QHash<QString, QString> usedNames;      // lower-case file name -> uuid
    const QFileInfoList files = QDir(dir).entryInfoList(QStringList() << QStringLiteral("*.sps"), QDir::Files);
    for (const QFileInfo &fi : files)
    {
        RemoteFile rf;
        if (!readRemote(fi.absoluteFilePath(), &rf))
            continue;   // not a songbook, or still being copied by the cloud app
        if (rf.uuid.isEmpty())
        {
            loose << rf;
            continue;
        }
        if (remote.contains(rf.uuid) && remote.value(rf.uuid).mtime >= rf.mtime)
            continue;   // two copies of the same songbook: the newer one counts
        remote.insert(rf.uuid, rf);
        usedNames.insert(fi.fileName().toLower(), rf.uuid);
    }

    // ---- this computer
    QHash<QString, Entry> map = loadMap();
    QStringList localIds;
    {
        QSqlQuery q;
        q.exec(QStringLiteral("SELECT id FROM Songbooks"));
        while (q.next())
            localIds << q.value(0).toString();
    }
    QHash<QString, QString> uuidOfLocal;
    for (auto it = map.begin(); it != map.end(); ++it)
        uuidOfLocal.insert(it.value().local, it.key());

    bool backedUp = false;
    auto beforeLocalChange = [&]() {
        if (!backedUp)
        {
            backupDatabase();
            backedUp = true;
        }
        res.changedLocal = true;
    };

    auto fileFor = [&](const QString &uuid, const QString &name) -> QString {
        if (remote.contains(uuid))
        {
            // keep the old file name unless the songbook was renamed
            const QString old = remote.value(uuid).path;
            if (QFileInfo(old).completeBaseName() == safeFileName(name))
                return old;
        }
        QString base = safeFileName(name);
        QString candidate = base + QStringLiteral(".sps");
        for (int n = 2; usedNames.contains(candidate.toLower()) && usedNames.value(candidate.toLower()) != uuid; ++n)
            candidate = QStringLiteral("%1 (%2).sps").arg(base).arg(n);
        return dir + QLatin1Char('/') + candidate;
    };

    auto upload = [&](const QString &localId, const QString &uuid) -> QString {
        Book b;
        if (!readLocal(localId, &b))
            return QString();
        const QString h = fingerprint(b);
        const QString path = fileFor(uuid, b.name);
        if (!writeRemote(b, uuid, h, path))
        {
            res.log << QStringLiteral("! could not write %1").arg(path);
            return QString();
        }
        if (remote.contains(uuid) && remote.value(uuid).path != path)
            QFile::remove(remote.value(uuid).path);     // the songbook was renamed
        usedNames.insert(QFileInfo(path).fileName().toLower(), uuid);
        RemoteFile rf;
        rf.path = path;
        rf.uuid = uuid;
        rf.hash = h;
        rf.book = b;
        remote.insert(uuid, rf);
        ++res.uploaded;
        res.log << QStringLiteral("↑ %1").arg(b.name);
        return h;
    };

    auto keepBoth = [&](const QString &uuid, Entry &e) {
        // the folder version becomes a new songbook here; this computer's version gets a new id
        beforeLocalChange();
        const RemoteFile &rf = remote[uuid];
        Book copy = rf.book;
        const QString newLocal = importLocal(copy);
        const QString myUuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
        {
            QSqlQuery q;
            q.prepare(QStringLiteral("UPDATE Songbooks SET name = ? WHERE id = ?"));
            q.addBindValue(rf.book.name + QStringLiteral(" (2)"));
            q.addBindValue(e.local);
            q.exec();
        }
        Entry mine;
        mine.local = e.local;
        mine.hash = upload(e.local, myUuid);
        map.insert(myUuid, mine);
        e.local = newLocal;
        e.hash = rf.hash;
        ++res.added;
        res.log << QStringLiteral("⇄ %1").arg(rf.book.name);
    };

    // ---- 1. songbooks this computer already shares
    const QStringList uuids = map.keys();
    for (const QString &uuid : uuids)
    {
        Entry e = map.value(uuid);
        if (e.detached)
            continue;
        const bool hasLocal = localIds.contains(e.local);
        const bool hasRemote = remote.contains(uuid);

        if (!hasLocal)
        {
            // deleted on this computer: move the file aside, so other computers keep theirs
            // but nobody gets it back from the folder
            if (hasRemote)
            {
                const QString trash = dir + QStringLiteral("/Удалённые сборники");
                QDir().mkpath(trash);
                const QString from = remote.value(uuid).path;
                const QString to = trash + QLatin1Char('/') + QFileInfo(from).fileName();
                QFile::remove(to);
                QFile::rename(from, to);
                res.log << QStringLiteral("× %1").arg(remote.value(uuid).book.name);
                remote.remove(uuid);
            }
            map.remove(uuid);
            continue;
        }

        if (!hasRemote)
        {
            if (e.hash.isEmpty())
                e.hash = upload(e.local, uuid);     // never written yet
            else
            {
                // the file was deleted from the folder on another computer: keep ours, stop sharing it
                e.detached = true;
                Book b;
                readLocal(e.local, &b);
                res.log << QStringLiteral("− %1").arg(b.name);
            }
            map.insert(uuid, e);
            continue;
        }

        const RemoteFile &rf = remote[uuid];
        const QString lh = localHash(e.local);
        if (lh == rf.hash)
        {
            e.hash = lh;
        }
        else if (lh == e.hash)
        {
            // only the folder copy changed
            if (applyIncoming)
            {
                beforeLocalChange();
                storeLocal(e.local, rf.book);
                e.hash = rf.hash;
                ++res.updated;
                res.log << QStringLiteral("↓ %1").arg(rf.book.name);
            }
            else
                ++res.pending;
        }
        else if (rf.hash == e.hash)
        {
            // only this computer changed it
            const QString h = upload(e.local, uuid);
            if (!h.isEmpty())
                e.hash = h;
        }
        else
        {
            // both changed since the last exchange
            const Choice c = (applyIncoming && resolver) ? resolver(rf.book.name, false) : Skip;
            if (c == TakeShared)
            {
                beforeLocalChange();
                storeLocal(e.local, rf.book);
                e.hash = rf.hash;
                ++res.updated;
                res.log << QStringLiteral("↓ %1").arg(rf.book.name);
            }
            else if (c == KeepMine)
            {
                const QString h = upload(e.local, uuid);
                if (!h.isEmpty())
                    e.hash = h;
            }
            else if (c == KeepBoth)
                keepBoth(uuid, e);
            else
                ++res.conflicts;
        }
        map.insert(uuid, e);
    }

    // ---- 2. local songbooks not shared yet
    QSet<QString> mappedRemote;
    for (auto it = map.begin(); it != map.end(); ++it)
        mappedRemote.insert(it.key());
    for (const QString &id : std::as_const(localIds))
    {
        bool known = false;
        for (auto it = map.begin(); it != map.end(); ++it)
            if (it.value().local == id)
                known = true;
        if (known)
            continue;

        Book b;
        if (!readLocal(id, &b))
            continue;
        const QString lh = fingerprint(b);

        // the folder may already have a songbook with the same name (this computer joins later)
        QString match;
        for (auto it = remote.begin(); it != remote.end(); ++it)
            if (!mappedRemote.contains(it.key()) && it.value().book.name.compare(b.name, Qt::CaseInsensitive) == 0)
                match = it.key();

        if (match.isEmpty())
        {
            const QString uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
            Entry e;
            e.local = id;
            e.hash = upload(id, uuid);
            map.insert(uuid, e);
            mappedRemote.insert(uuid);
            continue;
        }

        Entry e;
        e.local = id;
        mappedRemote.insert(match);
        if (remote.value(match).hash == lh)
        {
            e.hash = lh;
            map.insert(match, e);
            continue;
        }
        const Choice c = (applyIncoming && resolver) ? resolver(b.name, true) : Skip;
        if (c == TakeShared)
        {
            beforeLocalChange();
            storeLocal(id, remote.value(match).book);
            e.hash = remote.value(match).hash;
            ++res.updated;
            res.log << QStringLiteral("↓ %1").arg(b.name);
            map.insert(match, e);
        }
        else if (c == KeepMine)
        {
            e.hash = upload(id, match);
            map.insert(match, e);
        }
        else if (c == KeepBoth)
        {
            e.hash = QStringLiteral("-");   // differs from both: handled by keepBoth
            keepBoth(match, e);
            map.insert(match, e);
        }
        else
        {
            mappedRemote.remove(match);
            ++res.conflicts;
        }
    }

    // ---- 3. songbooks in the folder that this computer does not have
    for (auto it = remote.begin(); it != remote.end(); ++it)
    {
        if (map.contains(it.key()))
            continue;
        if (!applyIncoming)
        {
            ++res.pending;
            continue;
        }
        beforeLocalChange();
        Entry e;
        e.local = importLocal(it.value().book);
        e.hash = it.value().hash;
        if (!e.local.isEmpty())
        {
            map.insert(it.key(), e);
            ++res.added;
            res.log << QStringLiteral("+ %1").arg(it.value().book.name);
        }
    }

    // ---- 4. .sps files put into the folder by hand: imported once, then shared like the others
    for (const RemoteFile &rf : std::as_const(loose))
    {
        if (!applyIncoming)
        {
            ++res.pending;
            continue;
        }
        beforeLocalChange();
        const QString id = importLocal(rf.book);
        if (id.isEmpty())
            continue;
        const QString uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
        Entry e;
        e.local = id;
        const QString h = fingerprint(rf.book);
        if (writeRemote(rf.book, uuid, h, rf.path))
            e.hash = h;
        map.insert(uuid, e);
        ++res.added;
        res.log << QStringLiteral("+ %1").arg(rf.book.name);
    }

    saveMap(map);
    return res;
}
