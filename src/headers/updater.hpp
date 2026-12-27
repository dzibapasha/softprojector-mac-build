// One-click update: the program asks GitHub for the newest build, downloads it,
// and a small helper script swaps the program while it is closed.
// The song database (spData.sqlite) and other user files are carried over,
// and a copy of the database is kept in ~/Library/Application Support/SoftProjector/backups.
#ifndef UPDATER_HPP
#define UPDATER_HPP

#include <QObject>
#include <QString>
#include <QUrl>

class QWidget;
class QNetworkAccessManager;

class SpUpdater : public QObject
{
    Q_OBJECT

public:
    SpUpdater(QWidget *window, QObject *parent = nullptr);

    void setLang(const QString &lang) { m_lang = lang; }
    static int currentBuild();
    int latestBuild() const { return m_latest; }
    static int skippedBuild(); // "Skip this version": that build is not offered by itself

    // interactive = the user chose the menu item: messages are shown and the install is offered.
    // Otherwise only updateAvailable() is emitted (a check in the background).
    void check(bool interactive);
    // true from a check the user asked for until its window is closed: no second window meanwhile
    bool windowRunning() const { return m_interactive; }

signals:
    void updateAvailable(int build);
    void checked(bool ok, int latest, const QString &assetUrl);

private:
    void install();
    QString t(const char *en, const char *ru, const char *ua) const;

    QWidget *m_window;
    QNetworkAccessManager *m_net;
    QString m_lang = QStringLiteral("en");
    int m_latest = 0;
    QUrl m_asset;
    bool m_busy = false;
    bool m_interactive = false;
};

#endif // UPDATER_HPP
