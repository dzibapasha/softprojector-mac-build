/***************************************************************************
//
//  SoftProjector - an open source media projection software
//  Web remote: a small HTTP server built into the program so that a worship
//  leader can control the projector from a tablet or a phone (Safari/Chrome)
//  while the operator keeps full control on the computer.
//
//  Nothing in this file touches the projector directly. Every command goes
//  through the public remote* methods of SoftProjector, which call the same
//  functions the mouse and the keyboard use.
//
***************************************************************************/

#ifndef REMOTESERVER_HPP
#define REMOTESERVER_HPP

#include <QObject>
#include <QDialog>
#include <QHash>
#include <QList>
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QJsonObject>
#include <QUrlQuery>

class QTcpServer;
class QTcpSocket;
class QTimer;
class QCheckBox;
class QSpinBox;
class QLineEdit;
class QLabel;
class SoftProjector;

// Returns the text for the language selected in the program (lang is "en", "ru" or "ua").
QString remoteText(const QString &lang, const char *en, const char *ru, const char *ua);

// A QR code picture of the given text (used for the web remote address).
class QPixmap;
QPixmap remoteQrPixmap(const QString &text, int size);

// macOS only (appnap_mac.mm): keeps the program awake while it is behind other windows. Does nothing elsewhere.
void remotePreventAppNap();

class RemoteServer : public QObject
{
    Q_OBJECT

public:
    explicit RemoteServer(SoftProjector *sp, QObject *parent = nullptr);
    ~RemoteServer() override;

    bool isEnabled() const { return m_enabled; }
    bool isRunning() const;
    bool isLocked() const { return m_locked; }
    int port() const { return m_port; }
    QString pin() const { return m_pin; }
    QString lastError() const { return m_lastError; }
    int activeClients() const;
    QStringList urls(int port) const;
    QString bestUrl(int port) const;

    // Saves the settings and restarts the server if needed.
    void setConfig(bool enabled, int port, const QString &pin);
    // While locked, tablets can look but cannot change anything on the projector.
    void setLocked(bool locked);

    static QString randomPin();

    // Phones and tablets that used the remote since the program started, and blocked ones.
    struct DeviceRow
    {
        QString id;
        QString name;     // typed on the device ("Павел")
        QString kind;     // iPad, iPhone, Android tablet, ...
        QString ip;
        qint64 firstSeen = 0;
        qint64 lastSeen = 0;
        int actions = 0;  // commands sent (show, next, ...)
        bool blocked = false;
    };
    QList<DeviceRow> devices() const;
    void setDeviceBlocked(const QString &id, bool blocked);
    void forgetDevice(const QString &id);

signals:
    void statusChanged();
    void devicesChanged();
    void remoteAction(const QString &text);

private slots:
    void onNewConnection();
    void onReadyRead();
    void onSocketGone();
    void pollStatus();

private:
    struct Request
    {
        QString method;
        QString path;
        QUrlQuery query;
        QHash<QByteArray, QByteArray> headers;
        QByteArray body;
    };

    struct SongIndexEntry
    {
        int id;
        int number;
        int bookId;
        QString book;
        QString title;
        QString titleN;   // normalized title, for searching
        QString textN;    // normalized lyrics, for searching
        QStringList startsN; // normalized first line of every verse and chorus
    };

    struct FailInfo
    {
        int count = 0;
        qint64 first = 0;
        qint64 blockedUntil = 0;
    };

    void loadSettings();
    void saveSettings();
    void start();
    void stop();

    void handleRequest(QTcpSocket *s, const Request &req);
    void handleCommand(QTcpSocket *s, const QString &ip, const QJsonObject &o);
    bool authorize(const QString &ip, const Request &req, int *errorCode);
    void markSeen(const QString &ip);
    QString noteDevice(const QString &ip, const Request &req, bool action = false);
    bool deviceBlocked(const QString &ip, const Request &req) const;
    static QString deviceIdOf(const QString &ip, const Request &req);
    void loadBlocked();
    void saveBlocked();
    void handleUpload(QTcpSocket *s, const Request &req);
    void handleUploadDone(QTcpSocket *s, const QString &ip, const Request &req);

    QJsonObject buildState();
    QJsonObject searchSongs(const QString &query, int bookId = 0, bool startsWith = false);
public:
    // Songs mentioned or sung in words heard from the broadcast: (song id, "Book 245 - Title")
    QList<QPair<int, QString>> voiceSongs(const QString &heard);
private:
    QJsonObject listSongbooks();
    void ensureIndex();

    void respond(QTcpSocket *s, int code, const QByteArray &contentType,
                 const QByteArray &body, const QByteArray &extraHeaders = QByteArray());
    void respondJson(QTcpSocket *s, int code, const QJsonObject &obj);
    void respondError(QTcpSocket *s, int code, const char *message);

    SoftProjector *m_sp;
    QTcpServer *m_server;
    QTimer *m_statusTimer;
    QByteArray m_page;

    bool m_enabled = false;
    bool m_locked = false;
    int m_port = 8765;
    QString m_pin;
    QString m_cmdDevice;   // name (or kind) of the device whose command is being handled
    QString m_lastError;

    QHash<QTcpSocket *, QByteArray> m_buffers;
    QHash<QString, FailInfo> m_fails;
    QHash<QString, qint64> m_seen;
    QHash<QString, DeviceRow> m_devices;
    QHash<QString, QString> m_blocked;     // device id -> name, kept between starts
    QHash<QString, QString> m_uploads;     // batch -> folder with the files sent so far
    int m_lastClientCount = 0;

    int m_rev = 1;
    QByteArray m_lastSig;

    QList<SongIndexEntry> m_index;
    qint64 m_indexChanges = -1;
    qint64 m_indexBuiltAt = 0;
};

// Settings window: on/off, port, PIN and the addresses to type on the tablet.
class RemoteDialog : public QDialog
{
    Q_OBJECT

public:
    RemoteDialog(RemoteServer *server, const QString &lang, QWidget *parent = nullptr);

public slots:
    void accept() override;

private slots:
    void newPin();
    void refreshUrls();

private:
    RemoteServer *m_server;
    QString m_lang;
    QCheckBox *m_enable;
    QSpinBox *m_port;
    QLineEdit *m_pin;
    QLabel *m_urls;
    QLabel *m_qr;
};

#endif // REMOTESERVER_HPP
