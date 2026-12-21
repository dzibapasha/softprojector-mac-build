// Shared songbook folder ("общая папка сборников").
//
// Every songbook is kept as one .sps file (the usual SoftProjector songbook file) in a folder
// that a cloud service copies between computers, e.g. a folder on Google Drive, iCloud Drive or Dropbox.
// The program never talks to the cloud itself: the cloud app on each computer syncs the folder.
//
// Each file carries a SyncInfo table with the songbook's permanent id (uuid) and a fingerprint (hash)
// of its songs. Each computer remembers, per songbook, the fingerprint it last exchanged with the folder.
// So it can tell who changed what:
//   only this computer changed it   -> the file in the folder is updated
//   only the folder copy changed    -> this computer takes the new version
//   both changed                    -> a conflict: the person chooses (or both versions are kept)
// Old .sps files without SyncInfo, dropped into the folder by hand, are imported as new songbooks.
// A copy of the song database is saved before songs from the folder replace local ones.
#ifndef SONGSYNC_HPP
#define SONGSYNC_HPP

#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

class SongSync : public QObject
{
    Q_OBJECT

public:
    enum Choice { TakeShared, KeepMine, KeepBoth, Skip };

    struct Result
    {
        bool ok = true;
        QString error;
        int uploaded = 0;     // songbooks written to the folder
        int updated = 0;      // local songbooks replaced by the folder version
        int added = 0;        // songbooks new to this computer
        int conflicts = 0;    // left for later (no one to ask)
        int pending = 0;      // changes in the folder not taken yet (applyIncoming = false)
        bool changedLocal = false;
        QStringList log;      // one line per change, for the message and the log file
    };

    // title of the songbook; firstLink = the folder already had a songbook with this name
    // before this computer joined.
    using Resolver = std::function<Choice(const QString &title, bool firstLink)>;

    explicit SongSync(QObject *parent = nullptr);

    static QString folder();                 // empty = not set up
    static void setFolder(const QString &dir);

    // applyIncoming = take changes from the folder into this computer's songbooks.
    // Without it, only this computer's changes are written to the folder (safe during a service).
    Result sync(bool applyIncoming, const Resolver &resolver = Resolver());

    // Fingerprint of a local songbook (used by the tests and the sync).
    static QString localHash(const QString &songbookId);

private:
    QString m_lang;
};

#endif // SONGSYNC_HPP
