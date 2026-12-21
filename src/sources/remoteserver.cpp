/***************************************************************************
//
//  SoftProjector - an open source media projection software
//  Web remote server. See remoteserver.hpp for the overview.
//
//  Endpoints (all answers are JSON, except the page itself):
//    GET  /                  the control page for the tablet (no PIN needed, it contains no data)
//    GET  /api/state?rev=N   what is on the screen and the service plan
//    GET  /api/songbooks     list of songbooks with the number of songs in each
//    GET  /api/songs?q=...&book=ID   search songs by number, title or lyrics;
//                            with "book" and no "q": every song of that songbook
//    GET  /api/song?id=N     one song split into verses  (or ?plan=N for a song from the plan)
//    POST /api/cmd           a command: next, prev, show, clear, song, plan_add, plan_go
//  Every /api request must carry the PIN in the X-Pin header.
//
***************************************************************************/

#include "../headers/remoteserver.hpp"
#include "../headers/songbookorder.hpp"
#include "../headers/song.hpp"
#include <QPixmap>
#include <QImage>
#include "../headers/qrcodegen.hpp"
#include "../headers/softprojector.hpp"

#include <algorithm>

#include <QCheckBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkInterface>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSettings>
#include <QSpinBox>
#include <QSqlQuery>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------

#ifndef Q_OS_MAC
void remotePreventAppNap()
{
}
#endif

QString remoteText(const QString &lang, const char *en, const char *ru, const char *ua)
{
    if (lang == QLatin1String("ru"))
        return QString::fromUtf8(ru);
    if (lang == QLatin1String("ua"))
        return QString::fromUtf8(ua);
    return QString::fromUtf8(en);
}

static QString peerIp(QTcpSocket *s)
{
    QString ip = s->peerAddress().toString();
    if (ip.startsWith(QLatin1String("::ffff:")))
        ip = ip.mid(7);
    return ip;
}

// Compares two byte strings without stopping at the first difference.
static bool safeEqual(const QByteArray &a, const QByteArray &b)
{
    int diff = a.size() ^ b.size();
    const int n = qMin(a.size(), b.size());
    for (int i = 0; i < n; ++i)
        diff |= (a.at(i) ^ b.at(i));
    return diff == 0;
}

// Lower case, and "ё" is treated as "е", so that people can type either.
// Lower case, ё -> е, punctuation ignored: "Иисус, мой Спаситель!" matches "иисус мой спаситель".
static QString normalizeForSearch(const QString &text)
{
    QString r = text.toLower();
    r.replace(QChar(0x0451), QChar(0x0435));
    static const QRegularExpression notWord(QStringLiteral("[^\\p{L}\\p{N}]+"));
    r.replace(notWord, QStringLiteral(" "));
    return r.simplified();
}

// ---------------------------------------------------------------------------
// RemoteServer
// ---------------------------------------------------------------------------

RemoteServer::RemoteServer(SoftProjector *sp, QObject *parent)
    : QObject(parent), m_sp(sp)
{
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &RemoteServer::onNewConnection);

    QFile page(QStringLiteral(":/remote/index.html"));
    if (page.open(QIODevice::ReadOnly))
        m_page = page.readAll();

    // A random start value, so that a tablet never mistakes a restarted program for "nothing changed".
    m_rev = QRandomGenerator::global()->bounded(1000000) + 1;

    loadSettings();

    m_statusTimer = new QTimer(this);
    connect(m_statusTimer, &QTimer::timeout, this, &RemoteServer::pollStatus);
    m_statusTimer->start(2000);

    // Stop answering before the main window starts to be destroyed.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this]() { stop(); });

    if (m_enabled)
        start();
}

RemoteServer::~RemoteServer()
{
    stop();
}

QString RemoteServer::randomPin()
{
    return QString::number(QRandomGenerator::global()->bounded(100000, 1000000));
}

bool RemoteServer::isRunning() const
{
    return m_server->isListening();
}

void RemoteServer::loadSettings()
{
    QSettings s(QStringLiteral("SoftProjector"), QStringLiteral("WebRemote"));
    m_enabled = s.value(QStringLiteral("enabled"), false).toBool();
    m_port = s.value(QStringLiteral("port"), 8765).toInt();
    if (m_port < 1024 || m_port > 65535)
        m_port = 8765;
    m_pin = s.value(QStringLiteral("pin")).toString();
    if (m_pin.length() < 4)
    {
        m_pin = randomPin();
        s.setValue(QStringLiteral("pin"), m_pin);
    }

    // Automated tests switch the remote on with a fixed PIN. Nothing is saved in this case.
    const QByteArray testPin = qgetenv("SOFTPROJECTOR_REMOTE_TEST_PIN");
    if (testPin.length() >= 4)
    {
        m_enabled = true;
        m_pin = QString::fromUtf8(testPin);
    }
}

void RemoteServer::saveSettings()
{
    QSettings s(QStringLiteral("SoftProjector"), QStringLiteral("WebRemote"));
    s.setValue(QStringLiteral("enabled"), m_enabled);
    s.setValue(QStringLiteral("port"), m_port);
    s.setValue(QStringLiteral("pin"), m_pin);
}

void RemoteServer::setConfig(bool enabled, int port, const QString &pin)
{
    m_enabled = enabled;
    m_port = port;
    if (pin.length() >= 4)
        m_pin = pin;
    m_fails.clear();
    saveSettings();

    stop();
    if (m_enabled)
        start();
    else
        emit statusChanged();
}

void RemoteServer::setLocked(bool locked)
{
    if (m_locked == locked)
        return;
    m_locked = locked;
    emit statusChanged();
}

void RemoteServer::start()
{
    m_lastError.clear();
    if (!m_server->listen(QHostAddress::AnyIPv4, quint16(m_port)))
        m_lastError = m_server->errorString();
    else
        remotePreventAppNap();
    emit statusChanged();
}

void RemoteServer::stop()
{
    if (m_server->isListening())
        m_server->close();

    const QList<QTcpSocket *> sockets = m_server->findChildren<QTcpSocket *>();
    for (QTcpSocket *s : sockets)
        s->abort();
    m_seen.clear();
}

int RemoteServer::activeClients() const
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    int n = 0;
    for (auto it = m_seen.constBegin(); it != m_seen.constEnd(); ++it)
    {
        if (now - it.value() < 5000)
            ++n;
    }
    return n;
}

void RemoteServer::markSeen(const QString &ip)
{
    if (m_seen.size() > 100)
        m_seen.clear();
    m_seen.insert(ip, QDateTime::currentMSecsSinceEpoch());
}

void RemoteServer::pollStatus()
{
    const int n = activeClients();
    if (n != m_lastClientCount)
    {
        m_lastClientCount = n;
        emit statusChanged();
    }
}

QStringList RemoteServer::urls(int port) const
{
    QStringList out;
    const QList<QHostAddress> addresses = QNetworkInterface::allAddresses();
    for (const QHostAddress &a : addresses)
    {
        if (a.protocol() != QAbstractSocket::IPv4Protocol)
            continue;
        if (a.isLoopback() || a.isLinkLocal())
            continue;
        out << QStringLiteral("http://%1:%2").arg(a.toString()).arg(port);
    }

    QString host = QHostInfo::localHostName();
    if (host.endsWith(QLatin1String(".local")))
        host.chop(6);
    else if (host.endsWith(QLatin1String(".lan")))
        host.chop(4);
    if (!host.isEmpty() && !host.contains(QLatin1Char('.')))
        out << QStringLiteral("http://%1.local:%2").arg(host).arg(port);
    return out;
}

// ---------------------------------------------------------------------------
// connections
// ---------------------------------------------------------------------------

void RemoteServer::onNewConnection()
{
    while (m_server->hasPendingConnections())
    {
        QTcpSocket *s = m_server->nextPendingConnection();
        connect(s, &QTcpSocket::readyRead, this, &RemoteServer::onReadyRead);
        connect(s, &QTcpSocket::disconnected, this, &RemoteServer::onSocketGone);

        // A client that never finishes its request must not keep a connection open forever.
        QTimer::singleShot(10000, s, [s]() {
            if (s->state() != QAbstractSocket::UnconnectedState)
                s->abort();
        });
    }
}

void RemoteServer::onSocketGone()
{
    QTcpSocket *s = qobject_cast<QTcpSocket *>(sender());
    if (!s)
        return;
    m_buffers.remove(s);
    s->deleteLater();
}

void RemoteServer::onReadyRead()
{
    QTcpSocket *s = qobject_cast<QTcpSocket *>(sender());
    if (!s)
        return;

    // The answer has already been sent; ignore anything else this client says.
    if (s->property("done").toBool())
    {
        s->readAll();
        return;
    }

    QByteArray &buf = m_buffers[s];
    buf.append(s->readAll());

    if (buf.size() > 70000)
    {
        s->setProperty("done", true);
        m_buffers.remove(s);
        respondError(s, 413, "Request too large");
        return;
    }

    const int headEnd = buf.indexOf("\r\n\r\n");
    if (headEnd < 0)
        return; // the headers are not complete yet

    Request req;
    const QList<QByteArray> lines = buf.left(headEnd).split('\n');
    const QList<QByteArray> first = lines.first().trimmed().split(' ');
    if (first.size() < 2)
    {
        s->setProperty("done", true);
        m_buffers.remove(s);
        respondError(s, 400, "Bad request");
        return;
    }

    req.method = QString::fromLatin1(first.at(0)).toUpper();
    const QUrl url = QUrl::fromEncoded(first.at(1));
    req.path = url.path();
    req.query = QUrlQuery(url);

    for (int i = 1; i < lines.size(); ++i)
    {
        const QByteArray line = lines.at(i).trimmed();
        const int colon = line.indexOf(':');
        if (colon > 0)
            req.headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
    }

    bool ok = false;
    const int contentLength = req.headers.value(QByteArray("content-length"), QByteArray("0")).toInt(&ok);
    if (!ok || contentLength < 0 || contentLength > 49152)
    {
        s->setProperty("done", true);
        m_buffers.remove(s);
        respondError(s, 413, "Request too large");
        return;
    }

    if (buf.size() < headEnd + 4 + contentLength)
        return; // the body is not complete yet

    req.body = buf.mid(headEnd + 4, contentLength);

    // From here on "buf" must not be used any more: the entry is removed.
    s->setProperty("done", true);
    m_buffers.remove(s);

    handleRequest(s, req);
}

// ---------------------------------------------------------------------------
// answers
// ---------------------------------------------------------------------------

void RemoteServer::respond(QTcpSocket *s, int code, const QByteArray &contentType,
                           const QByteArray &body, const QByteArray &extraHeaders)
{
    QByteArray reason = "Error";
    switch (code)
    {
    case 200: reason = "OK"; break;
    case 204: reason = "No Content"; break;
    case 400: reason = "Bad Request"; break;
    case 401: reason = "Unauthorized"; break;
    case 404: reason = "Not Found"; break;
    case 405: reason = "Method Not Allowed"; break;
    case 413: reason = "Payload Too Large"; break;
    case 423: reason = "Locked"; break;
    case 429: reason = "Too Many Requests"; break;
    default: break;
    }

    QByteArray head;
    head.append("HTTP/1.1 ");
    head.append(QByteArray::number(code));
    head.append(' ');
    head.append(reason);
    head.append("\r\nContent-Type: ");
    head.append(contentType);
    head.append("\r\nContent-Length: ");
    head.append(QByteArray::number(body.size()));
    head.append("\r\n");
    if (!extraHeaders.contains("Cache-Control"))
        head.append("Cache-Control: no-store\r\n");
    head.append("X-Content-Type-Options: nosniff\r\nConnection: close\r\n");
    head.append(extraHeaders);
    head.append("\r\n");

    s->write(head);
    s->write(body);
    s->disconnectFromHost(); // closes after everything has been sent
}

void RemoteServer::respondJson(QTcpSocket *s, int code, const QJsonObject &obj)
{
    respond(s, code, QByteArray("application/json; charset=utf-8"),
            QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void RemoteServer::respondError(QTcpSocket *s, int code, const char *message)
{
    QJsonObject o;
    o.insert(QStringLiteral("ok"), false);
    o.insert(QStringLiteral("error"), QString::fromLatin1(message));
    respondJson(s, code, o);
}

// ---------------------------------------------------------------------------
// access control
// ---------------------------------------------------------------------------

bool RemoteServer::authorize(const QString &ip, const Request &req, int *errorCode)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    FailInfo fi = m_fails.value(ip);

    if (fi.blockedUntil > now)
    {
        *errorCode = 429;
        return false;
    }

    const QByteArray supplied = req.headers.value(QByteArray("x-pin"));
    if (safeEqual(supplied, m_pin.toUtf8()))
    {
        m_fails.remove(ip);
        return true;
    }

    // Wrong PIN: five mistakes within a minute block this address for a minute.
    if (now - fi.first > 60000)
    {
        fi.count = 0;
        fi.first = now;
    }
    ++fi.count;
    if (fi.count >= 5)
    {
        fi.blockedUntil = now + 60000;
        fi.count = 0;
    }
    m_fails.insert(ip, fi);

    *errorCode = 401;
    return false;
}

// ---------------------------------------------------------------------------
// request routing
// ---------------------------------------------------------------------------

void RemoteServer::handleRequest(QTcpSocket *s, const Request &req)
{
    const QString ip = peerIp(s);
    const bool isGet = (req.method == QLatin1String("GET"));
    const bool isPost = (req.method == QLatin1String("POST"));

    if (isGet && (req.path == QLatin1String("/") || req.path == QLatin1String("/index.html")))
    {
        if (m_page.isEmpty())
        {
            respondError(s, 404, "Page not found");
            return;
        }
        respond(s, 200, QByteArray("text/html; charset=utf-8"), m_page,
                QByteArray("Content-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; "
                           "style-src 'unsafe-inline'; connect-src 'self'; img-src 'self' blob:; manifest-src 'self'; "
                           "base-uri 'none'; form-action 'none'\r\n"
                           "Referrer-Policy: no-referrer\r\n"));
        return;
    }

    // Icons for "Add to Home Screen" and the web app description: public, no PIN needed.
    if (isGet && (req.path == QLatin1String("/icon-180.png") || req.path == QLatin1String("/icon-192.png")
                  || req.path == QLatin1String("/icon-512.png") || req.path == QLatin1String("/apple-touch-icon.png")
                  || req.path == QLatin1String("/apple-touch-icon-precomposed.png")
                  || req.path == QLatin1String("/manifest.webmanifest")))
    {
        QString name = req.path.mid(1);
        if (name.startsWith(QLatin1String("apple-touch-icon")))
            name = QStringLiteral("icon-180.png");
        QFile f(QStringLiteral(":/remote/") + name);
        if (!f.open(QIODevice::ReadOnly))
        {
            respondError(s, 404, "Not found");
            return;
        }
        const QByteArray type = name.endsWith(QLatin1String(".png")) ? QByteArray("image/png")
                                                                     : QByteArray("application/manifest+json");
        respond(s, 200, type, f.readAll(), QByteArray("Cache-Control: public, max-age=86400\r\n"));
        return;
    }

    if (req.path == QLatin1String("/favicon.ico"))
    {
        respond(s, 204, QByteArray("text/plain"), QByteArray());
        return;
    }

    if (!req.path.startsWith(QLatin1String("/api/")))
    {
        respondError(s, 404, "Not found");
        return;
    }

    int errorCode = 0;
    if (!authorize(ip, req, &errorCode))
    {
        respondError(s, errorCode, errorCode == 429 ? "Too many attempts" : "Wrong PIN");
        return;
    }
    markSeen(ip);

    if (isGet && req.path == QLatin1String("/api/state"))
    {
        const int clientRev = req.query.queryItemValue(QStringLiteral("rev")).toInt();
        QJsonObject st = buildState();
        if (clientRev == m_rev)
        {
            QJsonObject same;
            same.insert(QStringLiteral("ok"), true);
            same.insert(QStringLiteral("same"), true);
            same.insert(QStringLiteral("rev"), m_rev);
            respondJson(s, 200, same);
        }
        else
        {
            st.insert(QStringLiteral("ok"), true);
            respondJson(s, 200, st);
        }
        return;
    }

    if (isGet && req.path == QLatin1String("/api/songs"))
    {
        QString q = req.query.queryItemValue(QStringLiteral("q"), QUrl::FullyDecoded).trimmed();
        if (q.length() > 100)
            q.truncate(100);
        const int book = req.query.queryItemValue(QStringLiteral("book")).toInt();
        const bool starts = req.query.queryItemValue(QStringLiteral("mode")) == QLatin1String("start");
        respondJson(s, 200, searchSongs(q, book, starts));
        return;
    }

    if (isGet && req.path == QLatin1String("/api/songbooks"))
    {
        respondJson(s, 200, listSongbooks());
        return;
    }

    if (isGet && req.path == QLatin1String("/api/song"))
    {
        QJsonObject song;
        if (req.query.hasQueryItem(QStringLiteral("plan")))
            song = m_sp->remoteSongJsonFromPlan(req.query.queryItemValue(QStringLiteral("plan")).toInt());
        else
            song = m_sp->remoteSongJsonById(req.query.queryItemValue(QStringLiteral("id")).toInt());

        if (song.isEmpty())
            respondError(s, 404, "Song not found");
        else
            respondJson(s, 200, song);
        return;
    }

    if (isGet && req.path == QLatin1String("/api/slides"))
    {
        respondJson(s, 200, m_sp->remoteSlideShows());
        return;
    }

    if (isGet && req.path == QLatin1String("/api/slides/thumb"))
    {
        const QByteArray image = m_sp->remoteSlideThumb(req.query.queryItemValue(QStringLiteral("id")).toInt(),
                                                        req.query.queryItemValue(QStringLiteral("n")).toInt());
        if (image.isEmpty())
            respondError(s, 404, "Slide not found");
        else
            respond(s, 200, QByteArray("image/jpeg"), image, QByteArray("Cache-Control: private, max-age=3600\r\n"));
        return;
    }

    if (isGet && req.path == QLatin1String("/api/bible/books"))
    {
        respondJson(s, 200, m_sp->remoteBibleBooks());
        return;
    }

    if (isGet && req.path == QLatin1String("/api/bible/chapter"))
    {
        const QJsonObject chapter = m_sp->remoteBibleChapter(
                    req.query.queryItemValue(QStringLiteral("book"), QUrl::FullyDecoded),
                    req.query.queryItemValue(QStringLiteral("chapter")).toInt());
        if (chapter.isEmpty())
            respondError(s, 404, "Chapter not found");
        else
            respondJson(s, 200, chapter);
        return;
    }

    if (isGet && req.path == QLatin1String("/api/bible/search"))
    {
        QString q = req.query.queryItemValue(QStringLiteral("q"), QUrl::FullyDecoded).trimmed();
        if (q.length() > 100)
            q.truncate(100);
        respondJson(s, 200, m_sp->remoteBibleSearch(q));
        return;
    }

    if (isGet && req.path == QLatin1String("/api/announcements"))
    {
        respondJson(s, 200, m_sp->remoteAnnouncements());
        return;
    }

    // A song found on the internet: the tablet sends the copied words, the program splits them
    // into verses (preview) or saves the song in the "New songs" songbook (add).
    // Adding is allowed while the remote is locked; showing the song is not.
    if (isPost && (req.path == QLatin1String("/api/song_preview") || req.path == QLatin1String("/api/song_add")))
    {
        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(req.body, &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        {
            respondError(s, 400, "Bad JSON");
            return;
        }
        const QJsonObject o = doc.object();
        const QString title = o.value(QStringLiteral("title")).toString().left(200);
        const QString text = o.value(QStringLiteral("text")).toString().left(40000);
        if (req.path == QLatin1String("/api/song_preview"))
        {
            respondJson(s, 200, m_sp->remoteSongPreview(title, text));
            return;
        }
        QString book;
        const int id = m_sp->remoteAddSong(title, text, &book);
        if (id <= 0)
        {
            respondError(s, 400, "No song text");
            return;
        }
        QJsonObject res;
        res.insert(QStringLiteral("ok"), true);
        res.insert(QStringLiteral("id"), id);
        res.insert(QStringLiteral("book"), book);
        respondJson(s, 200, res);
        return;
    }

    // "Something is wrong" from a tablet: written to the program's log for the problem report.
    if (isPost && req.path == QLatin1String("/api/report"))
    {
        const QJsonObject o = QJsonDocument::fromJson(req.body).object();
        const QString text = o.value(QStringLiteral("text")).toString().left(2000).trimmed();
        if (text.isEmpty())
        {
            respondError(s, 400, "Empty");
            return;
        }
        m_sp->remoteTabletNote(ip, text + QStringLiteral(" | state: ")
                               + QString::fromUtf8(QJsonDocument(m_sp->remoteState()).toJson(QJsonDocument::Compact)).left(600));
        QJsonObject res;
        res.insert(QStringLiteral("ok"), true);
        respondJson(s, 200, res);
        return;
    }

    if (isPost && req.path == QLatin1String("/api/cmd"))
    {
        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(req.body, &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        {
            respondError(s, 400, "Bad JSON");
            return;
        }
        if (m_locked)
        {
            respondError(s, 423, "The remote is locked by the operator");
            return;
        }
        handleCommand(s, ip, doc.object());
        return;
    }

    respondError(s, 404, "Not found");
}

void RemoteServer::handleCommand(QTcpSocket *s, const QString &ip, const QJsonObject &o)
{
    const QString cmd = o.value(QStringLiteral("cmd")).toString();
    QString note = cmd;
    bool ok = true;

    if (cmd == QLatin1String("next"))
    {
        m_sp->remoteNext();
    }
    else if (cmd == QLatin1String("prev"))
    {
        m_sp->remotePrev();
    }
    else if (cmd == QLatin1String("show"))
    {
        m_sp->remoteShow();
    }
    else if (cmd == QLatin1String("clear"))
    {
        m_sp->remoteClear();
    }
    else if (cmd == QLatin1String("song"))
    {
        const int verse = o.value(QStringLiteral("verse")).toInt(0);
        if (o.value(QStringLiteral("source")).toString() == QLatin1String("plan"))
        {
            const int index = o.value(QStringLiteral("index")).toInt(-1);
            ok = m_sp->remoteShowPlanSong(index, verse);
            note = QStringLiteral("song from plan #%1, verse %2").arg(index + 1).arg(verse + 1);
        }
        else
        {
            const int id = o.value(QStringLiteral("id")).toInt(-1);
            ok = m_sp->remoteShowSongById(id, verse);
            note = QStringLiteral("song id %1, verse %2").arg(id).arg(verse + 1);
        }
    }
    else if (cmd == QLatin1String("bible") || cmd == QLatin1String("bible_plan_add"))
    {
        const QString book = o.value(QStringLiteral("book")).toString();
        const int chapter = o.value(QStringLiteral("chapter")).toInt(0);
        const int from = o.value(QStringLiteral("from")).toInt(0);
        const int to = o.value(QStringLiteral("to")).toInt(from);
        if (cmd == QLatin1String("bible"))
            ok = m_sp->remoteShowBible(book, chapter, from, to);
        else
            ok = m_sp->remoteScheduleAddBible(book, chapter, from, to);
        note = QStringLiteral("%1 %2 %3:%4-%5").arg(cmd, book).arg(chapter).arg(from).arg(to);
    }
    else if (cmd == QLatin1String("slides"))
    {
        const int id = o.value(QStringLiteral("id")).toInt(-1);
        const int index = o.value(QStringLiteral("index")).toInt(0);
        ok = m_sp->remoteShowSlideShow(id, index);
        note = QStringLiteral("slide show id %1, slide %2").arg(id).arg(index + 1);
    }
    else if (cmd == QLatin1String("announce"))
    {
        const int id = o.value(QStringLiteral("id")).toInt(-1);
        const int slide = o.value(QStringLiteral("slide")).toInt(0);
        ok = m_sp->remoteShowAnnouncement(id, slide);
        note = QStringLiteral("announcement id %1, slide %2").arg(id).arg(slide + 1);
    }
    else if (cmd == QLatin1String("goto"))
    {
        const int index = o.value(QStringLiteral("index")).toInt(-1);
        ok = m_sp->remoteGoto(index);
        note = QStringLiteral("go to slide %1").arg(index + 1);
    }
    else if (cmd == QLatin1String("plan_add"))
    {
        const int id = o.value(QStringLiteral("id")).toInt(-1);
        ok = m_sp->remoteScheduleAddSong(id);
        note = QStringLiteral("add song id %1 to plan").arg(id);
    }
    else if (cmd == QLatin1String("plan_go"))
    {
        const int index = o.value(QStringLiteral("index")).toInt(-1);
        ok = m_sp->remoteScheduleGo(index);
        note = QStringLiteral("show plan item #%1").arg(index + 1);
    }
    else
    {
        respondError(s, 400, "Unknown command");
        return;
    }

    if (!ok)
    {
        respondError(s, 404, "Item not found");
        return;
    }

    emit remoteAction(QStringLiteral("%1: %2").arg(ip, note));

    QJsonObject res;
    res.insert(QStringLiteral("ok"), true);
    res.insert(QStringLiteral("state"), buildState());
    respondJson(s, 200, res);
}

// ---------------------------------------------------------------------------
// state
// ---------------------------------------------------------------------------

QJsonObject RemoteServer::buildState()
{
    QJsonObject st = m_sp->remoteState();
    st.insert(QStringLiteral("locked"), m_locked);

    // The revision number grows every time something visible changes.
    const QByteArray sig = QJsonDocument(st).toJson(QJsonDocument::Compact);
    if (sig != m_lastSig)
    {
        m_lastSig = sig;
        ++m_rev;
    }
    st.insert(QStringLiteral("rev"), m_rev);
    return st;
}

// ---------------------------------------------------------------------------
// song search
// ---------------------------------------------------------------------------

void RemoteServer::ensureIndex()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    // SQLite counts every row this connection has changed. If the count moved,
    // a song was edited, added, deleted or counted, so the copy is rebuilt.
    qint64 changes = -1;
    QSqlQuery cq;
    if (cq.exec(QStringLiteral("SELECT total_changes()")) && cq.next())
        changes = cq.value(0).toLongLong();

    if (!m_index.isEmpty() && changes == m_indexChanges && now - m_indexBuiltAt < 15000)
        return;

    m_index.clear();

    QHash<QString, QString> books;
    QSqlQuery bq;
    if (bq.exec(QStringLiteral("SELECT id, name FROM Songbooks")))
    {
        while (bq.next())
            books.insert(bq.value(0).toString(), bq.value(1).toString());
    }

    QSqlQuery sq;
    if (sq.exec(QStringLiteral("SELECT id, songbook_id, number, title, song_text FROM Songs")))
    {
        while (sq.next())
        {
            SongIndexEntry e;
            e.id = sq.value(0).toInt();
            e.book = books.value(sq.value(1).toString());
            e.bookId = sq.value(1).toInt();
            e.number = sq.value(2).toInt();
            e.title = sq.value(3).toString();
            e.titleN = normalizeForSearch(e.title);
            const QString text = sq.value(4).toString();
            e.textN = normalizeForSearch(text);
            // first line of every verse and chorus, for "starts with" search
            bool takeNext = true;
            const QStringList lines = text.split(QLatin1Char('\n'));
            for (const QString &line : lines)
            {
                if (line.trimmed().isEmpty())
                    continue;
                if (isStanzaTitle(line.trimmed()))
                {
                    takeNext = true;
                    continue;
                }
                if (takeNext)
                {
                    e.startsN << normalizeForSearch(line);
                    takeNext = false;
                }
            }
            m_index.append(e);
        }
    }

    m_indexChanges = changes;
    m_indexBuiltAt = now;
}

QJsonObject RemoteServer::searchSongs(const QString &query, int bookId, bool startsWith)
{
    QJsonObject out;
    out.insert(QStringLiteral("ok"), true);
    QJsonArray results;

    const QString qn = normalizeForSearch(query).trimmed();
    if (qn.isEmpty() && bookId <= 0)
    {
        out.insert(QStringLiteral("results"), results);
        out.insert(QStringLiteral("total"), 0);
        return out;
    }

    ensureIndex();

    const QStringList terms = qn.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    bool isNumber = false;
    const int wantedNumber = qn.toInt(&isNumber);

    struct Hit
    {
        int score;
        int index;
    };
    QList<Hit> hits;

    for (int i = 0; i < m_index.size(); ++i)
    {
        const SongIndexEntry &e = m_index.at(i);
        int score = -1;

        if (bookId > 0 && e.bookId != bookId)
            continue;

        if (qn.isEmpty())
        {
            score = 0; // the whole songbook is listed, in number order
        }
        else if (isNumber && e.number == wantedNumber)
        {
            score = 0; // exact song number
        }
        else if (startsWith)
        {
            // "Starts with": the title or the first line of a verse or chorus begins with the words typed
            if (e.titleN.startsWith(qn))
                score = 1;
            else
            {
                for (const QString &l : e.startsN)
                {
                    if (l.startsWith(qn))
                    {
                        score = 2;
                        break;
                    }
                }
            }
        }
        else
        {
            bool inTitle = true;
            bool inAnything = true;
            for (const QString &t : terms)
            {
                const bool t1 = e.titleN.contains(t);
                if (!t1)
                    inTitle = false;
                if (!t1 && !e.textN.contains(t))
                    inAnything = false;
            }
            if (inTitle)
                score = e.titleN.startsWith(terms.first()) ? 1 : 2;
            else if (inAnything)
                score = 3; // found in the lyrics
        }

        if (score >= 0)
        {
            Hit h;
            h.score = score;
            h.index = i;
            hits.append(h);
        }
    }

    std::sort(hits.begin(), hits.end(), [this](const Hit &a, const Hit &b) {
        if (a.score != b.score)
            return a.score < b.score;
        const SongIndexEntry &x = m_index.at(a.index);
        const SongIndexEntry &y = m_index.at(b.index);
        if (x.book != y.book)
            return x.book < y.book;
        if (x.number != y.number)
            return x.number < y.number;
        return x.title < y.title;
    });

    const int limit = (qn.isEmpty() || bookId > 0) ? 5000 : 60;
    for (int i = 0; i < hits.size() && i < limit; ++i)
    {
        const SongIndexEntry &e = m_index.at(hits.at(i).index);
        QJsonObject r;
        r.insert(QStringLiteral("id"), e.id);
        r.insert(QStringLiteral("number"), e.number);
        r.insert(QStringLiteral("book"), e.book);
        r.insert(QStringLiteral("title"), e.title);
        results.append(r);
    }

    out.insert(QStringLiteral("results"), results);
    out.insert(QStringLiteral("total"), int(hits.size()));
    return out;
}

QJsonObject RemoteServer::listSongbooks()
{
    ensureIndex();

    QHash<int, int> counts;
    QHash<int, QString> names;
    for (const SongIndexEntry &e : std::as_const(m_index))
    {
        counts[e.bookId] += 1;
        names.insert(e.bookId, e.book);
    }

    // the order chosen in Database management (Up / Down); the rest by id, as in the program
    QList<int> ids = counts.keys();
    const QStringList order = spSongbookOrder();
    std::sort(ids.begin(), ids.end(), [&order](int a, int b) {
        return spSongbookRank(QString::number(a), order, a) < spSongbookRank(QString::number(b), order, b);
    });

    QJsonArray books;
    for (int id : std::as_const(ids))
    {
        QJsonObject b;
        b.insert(QStringLiteral("id"), id);
        b.insert(QStringLiteral("name"), names.value(id));
        b.insert(QStringLiteral("count"), counts.value(id));
        books.append(b);
    }

    QJsonObject out;
    out.insert(QStringLiteral("ok"), true);
    out.insert(QStringLiteral("books"), books);
    return out;
}


// ---------------------------------------------------------------------------
// QR code with the address of the web remote
// ---------------------------------------------------------------------------

// The address a tablet most likely reaches: a home/church network address first.
QString RemoteServer::bestUrl(int port) const
{
    const QStringList list = urls(port);
    for (const QString &prefix : { QStringLiteral("http://192.168."), QStringLiteral("http://10."), QStringLiteral("http://172.") })
    {
        for (const QString &u : list)
        {
            if (u.startsWith(prefix))
                return u;
        }
    }
    return list.isEmpty() ? QString() : list.first();
}

QPixmap remoteQrPixmap(const QString &text, int size)
{
    if (text.isEmpty())
        return QPixmap();
    const qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(text.toUtf8().constData(), qrcodegen::QrCode::Ecc::MEDIUM);
    const int border = 3;
    const int n = qr.getSize() + 2 * border;
    QImage img(n, n, QImage::Format_RGB32);
    img.fill(Qt::white);
    for (int y = 0; y < qr.getSize(); ++y)
        for (int x = 0; x < qr.getSize(); ++x)
            if (qr.getModule(x, y))
                img.setPixel(x + border, y + border, qRgb(0, 0, 0));
    const int scale = qMax(1, size / n);
    return QPixmap::fromImage(img.scaled(n * scale, n * scale, Qt::IgnoreAspectRatio, Qt::FastTransformation));
}

// ---------------------------------------------------------------------------
// RemoteDialog
// ---------------------------------------------------------------------------

RemoteDialog::RemoteDialog(RemoteServer *server, const QString &lang, QWidget *parent)
    : QDialog(parent), m_server(server), m_lang(lang)
{
    setWindowTitle(remoteText(lang, "Web remote", "Веб-пульт", "Веб-пульт"));
    setMinimumWidth(500);

    m_enable = new QCheckBox(remoteText(lang, "Enable the web remote",
                                        "Включить веб-пульт",
                                        "Увімкнути веб-пульт"), this);
    m_enable->setChecked(server->isEnabled());

    m_port = new QSpinBox(this);
    m_port->setRange(1024, 65535);
    m_port->setValue(server->port());

    m_pin = new QLineEdit(server->pin(), this);
    m_pin->setMaxLength(10);
    m_pin->setValidator(new QRegularExpressionValidator(
                            QRegularExpression(QStringLiteral("\\d{0,10}")), m_pin));

    QPushButton *newPinButton = new QPushButton(remoteText(lang, "New PIN", "Новый PIN", "Новий PIN"), this);
    connect(newPinButton, &QPushButton::clicked, this, &RemoteDialog::newPin);

    QHBoxLayout *pinRow = new QHBoxLayout;
    pinRow->addWidget(m_pin);
    pinRow->addWidget(newPinButton);

    QFormLayout *form = new QFormLayout;
    form->addRow(remoteText(lang, "Port:", "Порт:", "Порт:"), m_port);
    form->addRow(remoteText(lang, "PIN (4-10 digits):", "PIN-код (4-10 цифр):", "PIN-код (4-10 цифр):"), pinRow);

    QLabel *status = new QLabel(this);
    status->setWordWrap(true);
    if (server->isRunning())
        status->setText(remoteText(lang, "The web remote is running.",
                                   "Веб-пульт работает.",
                                   "Веб-пульт працює."));
    else if (server->isEnabled())
        status->setText(remoteText(lang, "The web remote could not start: ",
                                   "Веб-пульт не запустился: ",
                                   "Веб-пульт не запустився: ") + server->lastError());

    QLabel *addressTitle = new QLabel(remoteText(lang, "Open one of these addresses on the tablet:",
                                                 "Откройте на планшете один из этих адресов:",
                                                 "Відкрийте на планшеті одну з цих адрес:"), this);
    addressTitle->setWordWrap(true);

    m_qr = new QLabel(this);
    m_qr->setAlignment(Qt::AlignCenter);
    m_urls = new QLabel(this);
    m_urls->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_urls->setWordWrap(true);

    QLabel *help = new QLabel(remoteText(lang,
        "The tablet must be on the same Wi-Fi network as this computer. Open the address in Safari, "
        "enter the PIN, then tap Share and \"Add to Home Screen\".\n"
        "The first time, macOS may ask whether the program may accept incoming connections: choose Allow.\n"
        "Menu \"Web remote\" has a switch that locks the tablets to view-only at any moment.",
        "Планшет должен быть в той же сети Wi-Fi, что и этот компьютер. Откройте адрес в Safari, "
        "введите PIN-код, затем нажмите «Поделиться» и «На экран Домой».\n"
        "При первом запуске macOS может спросить, разрешить ли программе входящие подключения: нажмите «Разрешить».\n"
        "В меню «Веб-пульт» есть переключатель, который в любой момент переводит планшеты в режим «только просмотр».",
        "Планшет має бути в тій самій мережі Wi-Fi, що й цей комп’ютер. Відкрийте адресу в Safari, "
        "введіть PIN-код, потім натисніть «Поділитися» і «На початковий екран».\n"
        "Під час першого запуску macOS може спитати, чи дозволити програмі вхідні підключення: натисніть «Дозволити».\n"
        "У меню «Веб-пульт» є перемикач, який у будь-який момент переводить планшети в режим «лише перегляд»."),
        this);
    help->setWordWrap(true);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &RemoteDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &RemoteDialog::reject);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->addWidget(m_enable);
    layout->addLayout(form);
    layout->addWidget(status);
    layout->addSpacing(8);
    layout->addWidget(addressTitle);
    layout->addWidget(m_urls);
    layout->addWidget(m_qr);
    layout->addSpacing(8);
    layout->addWidget(help);
    layout->addWidget(buttons);

    connect(m_port, QOverload<int>::of(&QSpinBox::valueChanged), this, &RemoteDialog::refreshUrls);
    refreshUrls();
}

void RemoteDialog::refreshUrls()
{
    const QStringList list = m_server->urls(m_port->value());
    m_urls->setText(list.isEmpty() ? QStringLiteral("-") : list.join(QLatin1Char('\n')));
    // Pointing the tablet's camera at the code opens the remote (the PIN is still asked).
    m_qr->setPixmap(remoteQrPixmap(m_server->bestUrl(m_port->value()), 220));
}

void RemoteDialog::newPin()
{
    m_pin->setText(RemoteServer::randomPin());
}

void RemoteDialog::accept()
{
    const QString pin = m_pin->text().trimmed();
    if (m_enable->isChecked() && pin.length() < 4)
    {
        QMessageBox::warning(this, windowTitle(),
                             remoteText(m_lang, "The PIN must have at least 4 digits.",
                                        "PIN-код должен содержать не меньше 4 цифр.",
                                        "PIN-код має містити щонайменше 4 цифри."));
        return;
    }

    m_server->setConfig(m_enable->isChecked(), m_port->value(), pin);

    if (m_enable->isChecked() && !m_server->isRunning())
    {
        QMessageBox::warning(this, windowTitle(),
                             remoteText(m_lang, "The web remote could not start: ",
                                        "Веб-пульт не запустился: ",
                                        "Веб-пульт не запустився: ") + m_server->lastError());
    }
    QDialog::accept();
}
