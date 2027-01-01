#include "api_auth.h"
#include "api_routes.h"
#include "api_server.h"
#include "database.h"
#include "hub_nodes.h"
#include "utils.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <memory>

// This program as a hub: other machines reached under /n/<id>/ with one
// sign-in (docs/WEB-API-PLAN.md, "ศูนย์กลาง", H2). The other machine here is
// a stand-in on a real port, so what is checked is what crosses the wire:
// that the hub's secret never reaches it, that its key does, that nothing
// gets past the door without an administrator, and that what is passed on
// flows as it comes rather than being held here first.

// A machine at the other end. Answers a few paths, and keeps what it was asked.
class FakeNode : public QObject {
  Q_OBJECT

public:
  struct Asked {
    QByteArray head;
    qint64 bodyBytes = 0;
  };

  QByteArray key = "node-key-0123456789";
  QList<Asked> asked;

  bool start() {
    connect(&mServer, &QTcpServer::newConnection, this, [this]() {
      while (QTcpSocket *socket = mServer.nextPendingConnection()) {
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { read(socket); });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
      }
    });
    return mServer.listen(QHostAddress::LocalHost, 0);
  }
  quint16 port() const { return mServer.serverPort(); }

private:
  void read(QTcpSocket *socket) {
    QByteArray buffer = socket->property("buffer").toByteArray() + socket->readAll();
    socket->setProperty("buffer", buffer);
    const int end = buffer.indexOf("\r\n\r\n");
    if (end < 0 || socket->property("done").toBool()) {
      return;
    }
    const QByteArray head = buffer.left(end);
    qint64 length = 0;
    for (const QByteArray &line : head.split('\n')) {
      if (line.toLower().startsWith("content-length:")) {
        length = line.mid(15).trimmed().toLongLong();
      }
    }
    if (buffer.size() - end - 4 < length) {
      return;
    }
    const qint64 have = length;
    // Kept alive, as the real one is: what is left is the next request.
    socket->setProperty("buffer", buffer.mid(end + 4 + length));
    asked.append({head, have});

    const QByteArray target = head.split(' ').value(1).split('?').first();
    const bool keyed = head.contains("\r\nauthorization: Bearer " + key) ||
                       head.contains("\r\nAuthorization: Bearer " + key);
    if (target == "/") {
      answer(socket, 200, "text/html", "<html>the node's page</html>");
    } else if (target == "/api/v1/system") {
      if (keyed) {
        answer(socket, 200, "application/json", R"({"rcloneVersion":"fake"})");
      } else {
        answer(socket, 401, "application/json", R"({"error":"no"})");
      }
    } else if (target == "/api/v1/events") {
      socket->setProperty("done", true); // never ends: nothing after it
      // Two events a while apart, and never an end: the hub must pass the
      // first on before the second exists.
      socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                    "Connection: keep-alive\r\n\r\nevent: one\ndata: {}\n\n");
      QTimer::singleShot(400, socket, [socket]() {
        socket->write("event: two\ndata: {}\n\n");
      });
    } else if (target == "/hangup") {
      socket->write("HTTP/1.1 200 OK\r\nContent-Ty");
      socket->disconnectFromHost();
    } else if (target == "/big") {
      answer(socket, 200, "text/plain", QByteArray::number(have));
    } else {
      answer(socket, 404, "text/plain", "none");
    }
  }

  static void answer(QTcpSocket *socket, int status, const QByteArray &type,
                     const QByteArray &body) {
    socket->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Type: " +
                  type + "\r\nContent-Length: " + QByteArray::number(body.size()) +
                  "\r\nConnection: keep-alive\r\n\r\n" + body);
  }

  QTcpServer mServer;
};

// A machine's window, as its selkies serves it: a page, and a websocket
// that, once it is one, sends back whatever it gets.
class FakeDesktop : public QObject {
  Q_OBJECT

public:
  QList<QByteArray> heads;

  bool start() {
    connect(&mServer, &QTcpServer::newConnection, this, [this]() {
      while (QTcpSocket *socket = mServer.nextPendingConnection()) {
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { read(socket); });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
      }
    });
    return mServer.listen(QHostAddress::LocalHost, 0);
  }
  quint16 port() const { return mServer.serverPort(); }

private:
  void read(QTcpSocket *socket) {
    if (socket->property("open").toBool()) {
      socket->write("echo:" + socket->readAll());
      return;
    }
    QByteArray buffer = socket->property("buffer").toByteArray() + socket->readAll();
    socket->setProperty("buffer", buffer);
    const int end = buffer.indexOf("\r\n\r\n");
    if (end < 0) {
      return;
    }
    const QByteArray head = buffer.left(end);
    heads.append(head);
    if (head.toLower().contains("\r\nupgrade: websocket")) {
      socket->setProperty("open", true);
      socket->write("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                    "Connection: Upgrade\r\nSec-WebSocket-Accept: fake\r\n\r\n");
      const QByteArray early = buffer.mid(end + 4);
      if (!early.isEmpty()) {
        socket->write("echo:" + early);
      }
      return;
    }
    const QByteArray body = "<html>the desktop</html>";
    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " +
                  QByteArray::number(body.size()) + "\r\n\r\n" + body);
  }

  QTcpServer mServer;
};

class TestHub : public QObject {
  Q_OBJECT

private:
  static QString appDir() {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    return QCoreApplication::applicationDirPath();
#else
    return QDir(QString::fromLocal8Bit(qgetenv("XDG_CONFIG_HOME")))
        .filePath("rclone-browser");
#endif
  }

  static QString iniPath() {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    return QDir(appDir()).filePath(
        QFileInfo(QCoreApplication::applicationFilePath()).baseName() + ".ini");
#else
    return QDir(appDir()).filePath("rclone-browser.ini");
#endif
  }

  // The whole answer: up to its Content-Length, or until the hub closes.
  QByteArray send(const QByteArray &request, int ms = 8000) {
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, ApiServer::instance().port());
    QDeadlineTimer deadline(ms);
    while (socket.state() != QAbstractSocket::ConnectedState && !deadline.hasExpired()) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    socket.write(request);
    QByteArray answer;
    while (!deadline.hasExpired()) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
      answer += socket.readAll();
      const int end = answer.indexOf("\r\n\r\n");
      if (end >= 0) {
        const int at = answer.indexOf("Content-Length: ");
        if (at >= 0 && at < end) {
          const int length = answer.mid(at + 16).split('\r').first().toInt();
          if (answer.size() >= end + 4 + length) {
            break;
          }
        }
      }
      if (socket.state() == QAbstractSocket::UnconnectedState) {
        break;
      }
    }
    return answer;
  }

  QByteArray ask(const QByteArray &method, const QByteArray &target,
                 const QByteArray &secret, const QByteArray &body = QByteArray()) {
    QByteArray request = method + " " + target + " HTTP/1.1\r\nHost: hub\r\n";
    if (!secret.isEmpty()) {
      request += "Authorization: Bearer " + secret + "\r\n";
    }
    if (!body.isEmpty() || method == "POST" || method == "PUT") {
      request += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    }
    return send(request + "\r\n" + body);
  }

  static int statusOf(const QByteArray &response) {
    return response.left(64).split(' ').value(1).toInt();
  }
  static QJsonDocument bodyOf(const QByteArray &response) {
    const int at = response.indexOf("\r\n\r\n");
    return QJsonDocument::fromJson(response.mid(at + 4));
  }

  // A port nothing listens on.
  static quint16 closedPort() {
    QTcpServer server;
    server.listen(QHostAddress::LocalHost, 0);
    const quint16 port = server.serverPort();
    server.close();
    return port;
  }

  QByteArray nodeBody(const QString &id, quint16 port, const QByteArray &key) {
    QJsonObject object;
    object.insert(QStringLiteral("id"), id);
    object.insert(QStringLiteral("url"), QStringLiteral("http://127.0.0.1:%1").arg(port));
    object.insert(QStringLiteral("key"), QString::fromUtf8(key));
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
  }

  std::unique_ptr<QTemporaryDir> mScratch;
  QByteArray mToken;
  QByteArray mReadKey;
  FakeNode mNode;
  FakeDesktop mDesktop;
  QByteArray mControlKey;

  // A request with a cookie, and whatever else is given.
  QByteArray askWith(const QByteArray &target, const QByteArray &headers) {
    return send("GET " + target + " HTTP/1.1\r\nHost: hub\r\n" + headers + "\r\n");
  }
  static QByteArray passIn(const QByteArray &response) {
    const int at = response.indexOf("Set-Cookie: rb_desktop=");
    if (at < 0) {
      return QByteArray();
    }
    return response.mid(at + 23).split(';').first();
  }

private slots:
  void initTestCase() {
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    mScratch.reset(new QTemporaryDir);
    QVERIFY(mScratch->isValid());
    qputenv("XDG_CONFIG_HOME", mScratch->path().toLocal8Bit());
    QVERIFY(QDir().mkpath(appDir()));
#endif
    QFile ini(iniPath());
    QVERIFY(ini.open(QIODevice::WriteOnly | QIODevice::Truncate));
    ini.close();
    QVERIFY2(IsPortableMode(), "portable mode did not take effect");
    Database::setPath(QDir(appDir()).filePath(QStringLiteral("hub.db")));
    QFile::remove(Database::path());

    QString error;
    QVERIFY2(ApiServer::instance().start(QStringLiteral("127.0.0.1"), 0, &error),
             qPrintable(error));
    mToken = ApiServer::token().toUtf8();
    QString why;
    mReadKey = ApiAuth::Keys::instance()
                   .create(QStringLiteral("viewer"), ApiAuth::Scope::Read, nullptr, &why)
                   .toUtf8();
    QVERIFY2(!mReadKey.isEmpty(), qPrintable(why));
    QVERIFY(mNode.start());
    QVERIFY(mDesktop.start());
    mControlKey = ApiAuth::Keys::instance()
                      .create(QStringLiteral("controller"), ApiAuth::Scope::Control, nullptr, &why)
                      .toUtf8();
    QVERIFY2(!mControlKey.isEmpty(), qPrintable(why));
  }

  void cleanupTestCase() {
    QStringList missing = ApiRoutes::Unlisted();
    QVERIFY2(missing.isEmpty(), qPrintable(QStringLiteral("not in ApiRoutes: ") +
                                           missing.join(QStringLiteral(", "))));
    ApiServer::instance().stop();
    const QString path = Database::path();
    Database::closeForThread();
    QFile::remove(path);
    QFile::remove(iniPath());
  }

  void onlyAnAdministratorMayListOrAddMachines() {
    QCOMPARE(statusOf(ask("GET", "/api/v1/nodes", QByteArray())), 401);
    QCOMPARE(statusOf(ask("GET", "/api/v1/nodes", mReadKey)), 403);
    QCOMPARE(statusOf(ask("POST", "/api/v1/nodes", mReadKey,
                          nodeBody("viewer-made", mNode.port(), mNode.key))), 403);
  }

  void aMachineIsAddedAndItsKeyIsNeverShown() {
    const QByteArray added =
        ask("POST", "/api/v1/nodes", mToken, nodeBody("fake", mNode.port(), mNode.key));
    QCOMPARE(statusOf(added), 201);
    QVERIFY2(!added.contains(mNode.key), added.constData());

    const QByteArray listed = ask("GET", "/api/v1/nodes", mToken);
    QCOMPARE(statusOf(listed), 200);
    QVERIFY(!listed.contains(mNode.key));
    const QJsonObject first = bodyOf(listed).array().first().toObject();
    QCOMPARE(first.value(QStringLiteral("id")).toString(), QStringLiteral("fake"));
    QCOMPARE(first.value(QStringLiteral("hasKey")).toBool(), true);
    QCOMPARE(first.value(QStringLiteral("path")).toString(), QStringLiteral("/n/fake/"));
  }

  void anUnfitMachineIsRefused() {
    for (const QString &id : {QStringLiteral("a/b"), QStringLiteral(".."),
                              QStringLiteral("Upper"), QStringLiteral("local"),
                              QStringLiteral("fake")}) {
      QCOMPARE(statusOf(ask("POST", "/api/v1/nodes", mToken,
                            nodeBody(id, mNode.port(), mNode.key))),
               400);
    }
    QJsonObject withPath;
    withPath.insert(QStringLiteral("id"), QStringLiteral("pathy"));
    withPath.insert(QStringLiteral("url"), QStringLiteral("http://127.0.0.1:1/api/"));
    withPath.insert(QStringLiteral("key"), QStringLiteral("k"));
    QCOMPARE(statusOf(ask("POST", "/api/v1/nodes", mToken,
                          QJsonDocument(withPath).toJson())),
             400);
    QCOMPARE(statusOf(ask("POST", "/api/v1/nodes", mToken,
                          nodeBody("nokey", mNode.port(), QByteArray()))),
             400);
  }

  // The key is another machine's administrator's. In the settings it is
  // sealed for this user on Windows; never kept as given there.
  void theKeyIsSealedWhereItIsKept() {
    const QString kept = GetSettings()->value("Settings/hubNodes").toString();
    QVERIFY(kept.contains(QLatin1String("\"fake\"")));
#ifdef Q_OS_WIN
    QVERIFY2(!kept.contains(QString::fromUtf8(mNode.key)), qPrintable(kept));
    QVERIFY(kept.contains(QLatin1String("dpapi:")));
#endif
    HubNodes::Reload();
    HubNodes::Node node;
    QVERIFY(HubNodes::Find(QStringLiteral("fake"), &node));
    QCOMPARE(node.key.toUtf8(), mNode.key);
  }

  void anAddressWithoutItsSlashIsSentToOneWithIt() {
    const QByteArray answer = ask("GET", "/n/fake", QByteArray());
    QCOMPARE(statusOf(answer), 301);
    QVERIFY2(answer.contains("Location: /n/fake/"), answer.constData());
  }

  void thePageGoesThroughWithoutSigningIn() {
    const QByteArray answer = ask("GET", "/n/fake/", QByteArray());
    QCOMPARE(statusOf(answer), 200);
    QVERIFY(answer.contains("the node's page"));
    // So the browser does not send another request down a connection that
    // is about to close.
    QVERIFY2(answer.contains("Connection: close"), answer.constData());
    QVERIFY(!answer.contains("keep-alive"));
  }

  // The door. Without it, the hub would hand an administrator's key of
  // another machine to anybody who could reach this one.
  void theApiOfAMachineNeedsAnAdministratorHere() {
    const int before = mNode.asked.size();
    QCOMPARE(statusOf(ask("GET", "/n/fake/api/v1/system", QByteArray())), 401);
    QCOMPARE(statusOf(ask("GET", "/n/fake/api/v1/system", "not-the-token")), 401);
    QCOMPARE(statusOf(ask("GET", "/n/fake/api/v1/system", mReadKey)), 403);
    QCOMPARE(mNode.asked.size(), before); // none of them reached it
  }

  void theMachineGetsItsKeyAndNeverTheHubsSecret() {
    const QByteArray answer = ask("GET", "/n/fake/api/v1/system?x=1", mToken);
    QCOMPARE(statusOf(answer), 200);
    QVERIFY(answer.contains("\"fake\""));
    const QByteArray head = mNode.asked.last().head;
    QVERIFY2(head.startsWith("GET /api/v1/system?x=1 HTTP/1.1"), head.constData());
    QVERIFY2(head.contains("Authorization: Bearer " + mNode.key), head.constData());
    QVERIFY2(!head.contains(mToken), head.constData());
    QVERIFY(head.contains("X-Forwarded-Prefix: /n/fake"));
  }

  // The hub reads the address decoded; the machine must get it encoded once,
  // not twice -- a film's name has spaces and is often not in English.
  void aNameIsPassedOnEncodedOnce() {
    ask("GET", "/n/fake/stream/x/a%20b%E0%B8%81.mkv?t=1", mToken);
    const QByteArray head = mNode.asked.last().head;
    QVERIFY2(head.startsWith("GET /stream/x/a%20b%E0%B8%81.mkv?t=1 HTTP/1.1"),
             head.left(80).constData());
  }

  // Signing in from a machine's page is signing in here: the machine is not
  // asked.
  void signingInUnderAPrefixIsTheHubs() {
    const int before = mNode.asked.size();
    const QByteArray answer = ask("GET", "/n/fake/api/v1/auth", QByteArray());
    QCOMPARE(statusOf(answer), 200);
    QCOMPARE(mNode.asked.size(), before);
  }

  // Held here until it ended, an event stream would never arrive at all.
  void anEventStreamFlowsAsItComes() {
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, ApiServer::instance().port());
    QVERIFY(socket.waitForConnected(3000) || socket.state() == QAbstractSocket::ConnectedState);
    socket.write("GET /n/fake/api/v1/events HTTP/1.1\r\nHost: hub\r\nAuthorization: Bearer " +
                 mToken + "\r\n\r\n");
    QByteArray seen;
    QDeadlineTimer deadline(5000);
    while (!seen.contains("event: one") && !deadline.hasExpired()) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
      seen += socket.readAll();
    }
    QVERIFY2(seen.contains("event: one"), seen.constData());
    QVERIFY(!seen.contains("event: two")); // the first came before the second was sent
    while (!seen.contains("event: two") && !deadline.hasExpired()) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
      seen += socket.readAll();
    }
    QVERIFY(seen.contains("event: two"));
  }

  void aBigBodyIsPassedOnWhole() {
    const QByteArray body(8 * 1024 * 1024, 'x');
    const QByteArray answer = ask("POST", "/n/fake/big", mToken, body);
    QCOMPARE(statusOf(answer), 200);
    QVERIFY2(answer.endsWith(QByteArray::number(body.size())), answer.right(40).constData());
  }

  void aMachineThatHangsUpIsSaidToBeOff() {
    const QByteArray answer = ask("GET", "/n/fake/hangup", mToken);
    QCOMPARE(statusOf(answer), 502);
    QVERIFY(answer.contains("without answering"));
  }

  void anUnknownMachineIsNotFound() {
    QCOMPARE(statusOf(ask("GET", "/n/nobody/", mToken)), 404);
    QCOMPARE(statusOf(ask("GET", "/n/../api/v1/system", mToken)), 404);
  }

  void aMachineThatDoesNotAnswerIsSaidToBeOff() {
    QVERIFY(HubNodes::Add({QStringLiteral("off"), QString(),
                           QUrl(QStringLiteral("http://127.0.0.1:%1").arg(closedPort())),
                           QStringLiteral("k"), QDateTime()},
                          nullptr));
    QElapsedTimer took;
    took.start();
    const QByteArray answer = ask("GET", "/n/off/api/v1/system", mToken);
    QCOMPARE(statusOf(answer), 502);
    QCOMPARE(bodyOf(answer).object().value(QStringLiteral("code")).toString(),
             QStringLiteral("node_offline"));
    QVERIFY(took.elapsed() < 6000);
  }

  void thisMachineIsReachedTheSameWay() {
    const QByteArray answer = ask("GET", "/n/local/api/v1/system", mToken);
    QCOMPARE(statusOf(answer), 200);
    QVERIFY2(bodyOf(answer).object().contains(QStringLiteral("runningJobs")),
             answer.constData());
  }

  void aMachineIsTestedWithItsKey() {
    const QByteArray good = ask("POST", "/api/v1/nodes/fake/test", mToken);
    QCOMPARE(statusOf(good), 200);
    QCOMPARE(bodyOf(good).object().value(QStringLiteral("ok")).toBool(), true);

    QCOMPARE(statusOf(ask("PUT", "/api/v1/nodes/fake", mToken, R"({"key":"wrong"})")), 200);
    const QByteArray refused = ask("POST", "/api/v1/nodes/fake/test", mToken);
    QCOMPARE(statusOf(refused), 502);
    QVERIFY2(bodyOf(refused).object().value(QStringLiteral("error")).toString().contains(
                 QLatin1String("refused the key")),
             refused.constData());
    QCOMPARE(statusOf(ask("POST", "/api/v1/nodes/nobody/test", mToken)), 404);
  }

  // ---- its window (H4) ----------------------------------------------------

  void aDesktopAddressIsKeptAndShown() {
    // None yet: nothing to open, and no pass for it.
    QCOMPARE(statusOf(ask("GET", "/n/fake/desktop/", mToken)), 404);
    QCOMPARE(statusOf(ask("POST", "/api/v1/nodes/fake/desktop", mToken)), 404);
    QCOMPARE(statusOf(ask("PUT", "/api/v1/nodes/fake", mToken,
                          "{\"desktop\":\"http://127.0.0.1:1/some/path\"}")),
             400);
    const QByteArray set = ask("PUT", "/api/v1/nodes/fake", mToken,
                               QStringLiteral("{\"desktop\":\"http://127.0.0.1:%1\"}")
                                   .arg(mDesktop.port())
                                   .toUtf8());
    QCOMPARE(statusOf(set), 200);
    const QJsonObject node = bodyOf(set).object();
    QCOMPARE(node.value(QStringLiteral("desktopPath")).toString(),
             QStringLiteral("/n/fake/desktop/"));
    QVERIFY(node.value(QStringLiteral("desktop")).toString().endsWith(
        QString::number(mDesktop.port())));
  }

  void aDesktopAddressWithoutItsSlashIsSentToOneWithIt() {
    const QByteArray answer = ask("GET", "/n/fake/desktop", QByteArray());
    QCOMPARE(statusOf(answer), 301);
    QVERIFY2(answer.contains("Location: /n/fake/desktop/"), answer.constData());
  }

  // The door. A window shows and drives the whole machine: nobody without a
  // pass gets it, and the machine is not even asked.
  void aDesktopNeedsAPass() {
    const int before = mDesktop.heads.size();
    QCOMPARE(statusOf(ask("GET", "/n/fake/desktop/", QByteArray())), 401);
    QCOMPARE(statusOf(askWith("/n/fake/desktop/", "Cookie: rb_desktop=made-up\r\n")), 401);
    QCOMPARE(statusOf(ask("GET", "/n/fake/desktop/", mReadKey)), 401);
    QCOMPARE(statusOf(ask("GET", "/n/fake/desktop/", mControlKey)), 401);
    QCOMPARE(mDesktop.heads.size(), before);
  }

  void onlyAnAdministratorIsGivenAPass() {
    QCOMPARE(statusOf(ask("POST", "/api/v1/nodes/fake/desktop", QByteArray())), 401);
    QCOMPARE(statusOf(ask("POST", "/api/v1/nodes/fake/desktop", mControlKey)), 403);
    const QByteArray given = ask("POST", "/api/v1/nodes/fake/desktop", mToken);
    QCOMPARE(statusOf(given), 200);
    // Out of reach of the page's script, sent only by this site's own pages,
    // and only under /n/.
    const int at = given.indexOf("Set-Cookie: ");
    QVERIFY2(at >= 0, given.constData());
    const QByteArray cookie = given.mid(at).split('\r').first();
    QVERIFY2(cookie.contains("HttpOnly"), cookie.constData());
    QVERIFY2(cookie.contains("SameSite=Strict"), cookie.constData());
    QVERIFY2(cookie.contains("Path=/n/;"), cookie.constData());
    QVERIFY(passIn(given).size() >= 40);
    QVERIFY(!given.contains(mNode.key));
  }

  // With a pass: through, to the window's address, with neither the
  // machine's key nor the pass -- the window is not the API, and the pass is
  // the hub's.
  void aPassOpensTheDesktop() {
    const QByteArray pass = passIn(ask("POST", "/api/v1/nodes/fake/desktop", mToken));
    const QByteArray answer = askWith("/n/fake/desktop/assets/a.js?v=1",
                                      "Cookie: theirs=1; rb_desktop=" + pass + "\r\n");
    QCOMPARE(statusOf(answer), 200);
    QVERIFY(answer.contains("the desktop"));
    const QByteArray head = mDesktop.heads.last();
    QVERIFY2(head.startsWith("GET /assets/a.js?v=1 HTTP/1.1"), head.constData());
    QVERIFY2(!head.contains(mNode.key), head.constData());
    QVERIFY2(!head.contains("Bearer"), head.constData());
    QVERIFY2(!head.contains(pass), head.constData());
    QVERIFY2(head.contains("Cookie: theirs=1"), head.constData());
    QVERIFY(head.contains("X-Forwarded-Prefix: /n/fake/desktop"));
    // The node's own page is still its API address.
    QVERIFY(ask("GET", "/n/fake/", QByteArray()).contains("the node's page"));
  }

  // The picture goes by websocket: once the window says 101, the connection
  // is a pipe both ways.
  void theDesktopsWebsocketGoesThroughBothWays() {
    const QByteArray pass = passIn(ask("POST", "/api/v1/nodes/fake/desktop", mToken));
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, ApiServer::instance().port());
    QVERIFY(socket.waitForConnected(3000) || socket.state() == QAbstractSocket::ConnectedState);
    socket.write("GET /n/fake/desktop/websocket HTTP/1.1\r\nHost: hub\r\n"
                 "Connection: Upgrade\r\nUpgrade: websocket\r\n"
                 "Sec-WebSocket-Key: abc\r\nSec-WebSocket-Version: 13\r\n"
                 "Cookie: rb_desktop=" + pass + "\r\n\r\n");
    QByteArray seen;
    QDeadlineTimer deadline(5000);
    while (!seen.contains("\r\n\r\n") && !deadline.hasExpired()) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
      seen += socket.readAll();
    }
    QVERIFY2(seen.startsWith("HTTP/1.1 101"), seen.constData());
    QVERIFY2(seen.contains("Sec-WebSocket-Accept: fake"), seen.constData());
    QVERIFY2(!seen.contains("Connection: close"), seen.constData());
    const QByteArray asked = mDesktop.heads.last();
    QVERIFY2(asked.contains("Connection: Upgrade"), asked.constData());
    QVERIFY2(asked.contains("Upgrade: websocket"), asked.constData());
    QVERIFY2(asked.toLower().contains("sec-websocket-key: abc"), asked.constData());

    for (const QByteArray &frame : {QByteArray("one"), QByteArray("two")}) {
      seen.clear();
      socket.write(frame);
      while (!seen.contains("echo:" + frame) && !deadline.hasExpired()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        seen += socket.readAll();
      }
      QVERIFY2(seen.contains("echo:" + frame), seen.constData());
    }
  }

  void aPassIsGoneWhenForgotten() {
    const QByteArray pass = passIn(ask("POST", "/api/v1/nodes/fake/desktop", mToken));
    QVERIFY(HubNodes::AcceptsDesktopPass(QString::fromLatin1(pass)));
    HubNodes::ForgetDesktopPasses();
    QCOMPARE(statusOf(askWith("/n/fake/desktop/", "Cookie: rb_desktop=" + pass + "\r\n")),
             401);
  }

  void thisMachineHasNoDesktopToHandOn() {
    QCOMPARE(statusOf(ask("GET", "/n/local/desktop/", mToken)), 404);
  }

  void anEmptyDesktopAddressForgetsIt() {
    QCOMPARE(statusOf(ask("PUT", "/api/v1/nodes/fake", mToken, R"({"desktop":""})")), 200);
    HubNodes::Node node;
    QVERIFY(HubNodes::Find(QStringLiteral("fake"), &node));
    QVERIFY(node.desktop.isEmpty());
    QCOMPARE(statusOf(ask("GET", "/n/fake/desktop/", mToken)), 404);
  }

  // ---- the front page's pictures (H5) ---------------------------------------

  // Only a window has one; the daemon says so rather than sending nothing.
  void aMachineWithNoWindowHasNoPicture() {
    ApiServer::setScreenGrab(nullptr);
    QCOMPARE(statusOf(ask("GET", "/api/v1/screen", mToken)), 404);
    QCOMPARE(statusOf(ask("GET", "/n/local/api/v1/screen", mToken)), 404);
  }

  // A picture of the screen shows whatever is on it: an administrator's.
  void thePictureIsAnAdministratorsAndGoesThroughTheHub() {
    ApiServer::setScreenGrab([]() { return QByteArray("\xFF\xD8\xFF" "fake-jpeg", 12); });
    QCOMPARE(statusOf(ask("GET", "/api/v1/screen", QByteArray())), 401);
    QCOMPARE(statusOf(ask("GET", "/api/v1/screen", mReadKey)), 403);
    QCOMPARE(statusOf(ask("GET", "/api/v1/screen", mControlKey)), 403);
    const QByteArray here = ask("GET", "/api/v1/screen", mToken);
    QCOMPARE(statusOf(here), 200);
    QVERIFY2(here.contains("Content-Type: image/jpeg"), here.left(300).constData());
    QVERIFY(here.endsWith("fake-jpeg"));
    // The hub's card for itself asks the same way as for any other machine.
    const QByteArray via = ask("GET", "/n/local/api/v1/screen", mToken);
    QCOMPARE(statusOf(via), 200);
    QVERIFY(via.endsWith("fake-jpeg"));
    QCOMPARE(statusOf(ask("GET", "/n/local/api/v1/screen", mReadKey)), 403);

    ApiServer::setScreenGrab([]() { return QByteArray("\x89PNG\r\n", 6); });
    QVERIFY(ask("GET", "/api/v1/screen", mToken).contains("Content-Type: image/png"));
    ApiServer::setScreenGrab(nullptr);
  }

  void aMachineIsForgotten() {
    QCOMPARE(statusOf(ask("DELETE", "/api/v1/nodes/fake", mToken)), 200);
    QCOMPARE(statusOf(ask("GET", "/n/fake/", QByteArray())), 404);
    QCOMPARE(statusOf(ask("DELETE", "/api/v1/nodes/fake", mToken)), 404);
  }
};

QTEST_MAIN(TestHub)
#include "test_hub.moc"
