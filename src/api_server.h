#pragma once

// Orchestration (L2): the HTTP API.
//
// It speaks this program's language, not rclone's. The queue, the saved
// tasks and the schedules are things this application holds and "rclone rcd"
// knows nothing about, so proxying rclone would answer none of the questions
// a dashboard asks. See docs/API.md sections 11 and 13.
//
// Everything it reports comes from the same objects the window reads --
// AppCore, JobRegistry, JobQueue, SchedulerStore, RemoteRegistry -- which is
// the whole point of the layer split: there is one set of answers, not a
// window's and an API's.
//
// Security, from the first endpoint rather than added later:
//   - a token is required on every request except /api/v1/ping
//   - it listens on 127.0.0.1 unless somebody deliberately says otherwise
//   - command lines are redacted before they leave, because they carry
//     backend tokens and the remote-control password
//   - nothing here can change where rclone is or what scripts run: that
//     would turn a stolen token into "run any program on this machine"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>

#include <functional>
#include <QString>

class QTcpServer;
class QTcpSocket;
class QTimer;
struct HttpRequest;

class ApiServer : public QObject {
  Q_OBJECT

public:
  static ApiServer &instance();

  // Starts listening. Returns false and says why if it cannot -- a port
  // already taken is the usual reason, and a daemon that quietly did not
  // open its API would be worse than one that refused to start.
  bool start(const QString &address, quint16 port, QString *error = nullptr);
  void stop();

  bool isListening() const;
  quint16 port() const;

  // The token every request must carry. Made on first use and kept in the
  // settings: an API with no password on a machine somebody else can reach
  // is not something to leave as a default.
  static QString token();
  static void setToken(const QString &value);
  static QString ensureToken();

  // Whether this request may be answered at all: the token, or a session
  // handed out to somebody who knew the administrator password. One function
  // rather than a check per route, for the reason given in answer().
  static bool mayAsk(const HttpRequest &request);

  // Who is asking, and how much they may do: the token and a signed-in
  // administrator may do everything, a key as much as its level.
  struct Caller {
    bool known = false;
    int scope = 0;  // ApiAuth::Scope
    QString who;    // "api" for the token and sessions, "api:<key name>"
  };
  static Caller callerOf(const HttpRequest &request);

  // How long a stream may go with nobody playing it before it is stopped:
  // RB_STREAM_IDLE_MINUTES, or Settings/streamIdleMinutes, 30 when neither
  // is set; 0 is never. In milliseconds, and settable so a test need not
  // wait half an hour.
  static qint64 streamIdleLimitMs();
  static void setStreamIdleLimitMs(qint64 ms);

  // A picture of this machine's window, for a hub's front page: JPEG bytes,
  // or empty when there is no window. Set by the window (the core has none),
  // left unset by the daemon, which then answers 404. GET /api/v1/screen.
  using ScreenGrab = std::function<QByteArray()>;
  static void setScreenGrab(ScreenGrab grab);
  // The picture now, as the route gives it; empty with no window.
  static QByteArray grabScreen();

  // What GET /api/v1/system says: what is moving and how fast, the queue,
  // the scheduler, the last run that failed and the next one due. One
  // function, so a hub's overview in the window says what the page says.
  static QJsonObject systemSummary();

  // Who the request being answered came from. One request is answered at a
  // time, on this thread, so this is the one being answered.
  QString mCallerName;

  // Whether POST /shutdown is honoured. Off unless something says so: a
  // window is closed by whoever is sitting at it, and a page being able to
  // close it from somewhere else would be a surprise. The daemon switches it
  // on, because for a daemon there is nobody sitting anywhere.
  void setShutdownAllowed(bool allowed) { mShutdownAllowed = allowed; }

signals:
  void started(quint16 port);
  void stopped();

  // Somebody signed in asked for the program to stop. What that means is not
  // this class's business; main() connects it to the same road a signal from
  // the operating system takes.
  void shutdownRequested();

private:
  explicit ApiServer(QObject *parent = nullptr);

  void accept();
  void read(QTcpSocket *socket);
  void answer(QTcpSocket *socket, const HttpRequest &request);

  // The routes. Each returns a status and fills `body`; splitting them this
  // way keeps the socket handling out of the part worth reading.
  //
  // `contentType` is an out-parameter because one route -- a job's log --
  // answers with text rather than JSON, and a log delivered as a JSON string
  // is a log nobody can read in a browser.
  int route(const HttpRequest &request, QByteArray *body,
            QByteArray *contentType);

  // The reading half and the doing half, kept apart. A GET must never change
  // anything, and the surest way to keep that true is for the code that
  // answers one to have no way to.
  int get(const HttpRequest &request, QByteArray *body,
          QByteArray *contentType);
  int command(const HttpRequest &request, QByteArray *body);

  // The one connection that is not a question and an answer: it is held open
  // and written to as things happen. Polling /jobs once a second is what a
  // dashboard does when it has no other choice, and it means the news is
  // always up to a second old and the cost is paid whether anything happened
  // or not.
  // Everything that is not /api/, which is the Web UI and its 404s. Answered
  // without a token, deliberately: these are markup and script that say
  // nothing about this installation, and the page they make can ask the
  // daemon nothing until somebody types the token into it. A login page that
  // needs a login is a page nobody can reach.
  //
  // The files are a fixed list rather than a directory, so there is no path
  // from outside that turns into a file name.
  bool serveWebUi(const HttpRequest &request, QByteArray *body,
                  QByteArray *contentType, int *status);

  // Signing in, out, and changing the password. Kept apart from command()
  // because these are the only requests answered without being signed in
  // already, and that exception should be visible rather than buried among
  // the ordinary commands.
  int authCommand(const HttpRequest &request, QByteArray *body);

  // One directory of a remote. Unlike every other route this cannot answer
  // straight away -- rclone has to be run and waited for -- so it holds the
  // socket and writes when the answer arrives, the way the event stream
  // does. See docs/WEB-UI.md.
  void listDirectory(QTcpSocket *socket, const HttpRequest &request,
                     const QString &remote, const QString &path);
  // What a remote's backend can do, answered when rclone has said.
  void remoteCapabilities(QTcpSocket *socket, const QString &remote);

  // A test event to a webhook, answered when the address has answered.
  void testWebhook(QTcpSocket *socket, const QString &id);

  // The start of a file, for the page to show. Held open the same way.
  void readFile(QTcpSocket *socket, const HttpRequest &request,
                const QString &remote);

  // Something done to a remote's files: answered when rclone has finished,
  // with what it said if it did not manage. Held open like a listing, for
  // the same reason -- the caller wants to know whether the folder exists
  // now, not that somebody has been asked to make it.
  void remoteOperation(QTcpSocket *socket, const HttpRequest &request,
                       const QString &remote, const QString &operation);
  void answerWhenDone(QTcpSocket *socket, class RunningJob *job,
                      const QJsonObject &onSuccess, bool withOutput = false);

  // Something found out about a remote: the answer is what rclone printed,
  // so it is kept and handed to `read`, which turns it into the reply.
  void remoteQuestion(QTcpSocket *socket, const HttpRequest &request,
                      const QString &remote, const QString &question);

  void openEventStream(QTcpSocket *socket);

  // How one remote is set up, with its secrets taken out. Held open like a
  // question: rclone has to be asked. See rclone_config.h.
  void remoteConfig(QTcpSocket *socket, const QString &remote);
  // Making, changing, renaming and deleting a remote, which run rclone and
  // answer after. `remote` is empty when one is being made.
  void changeRemote(QTcpSocket *socket, const HttpRequest &request,
                    const QString &remote);

  // A running transfer's speed limit, or every one's, changed through its
  // own remote control -- an answer that has to wait for rclone.
  void changeBandwidth(QTcpSocket *socket, const HttpRequest &request,
                       const QString &requestId);

  // Runs `then` once rclone has described its backends, or after fifteen
  // seconds without -- what the settings of a remote are judged by.
  void afterBackendsAreKnown(QTcpSocket *socket, std::function<void()> then);

  // Passes a request for a stream on to the rclone that is serving it, and
  // what rclone says back to whoever asked. See RemoteOps::Stream().
  void relayStream(QTcpSocket *client, const HttpRequest &request);

  // Hands a request under /n/<id>/ on to that machine (hub_nodes.h), with
  // its key in place of whatever secret the browser sent, and the answer
  // back as it comes: the page, its API, its event stream and files sent
  // through it, none of it held here whole. Only this hub's own signed-in
  // administrators get past the door for the API; the page itself and
  // stream addresses go through unasked, as they do on that machine.
  // `firstBytes` is whatever of the body came with the head.
  void relayToNode(QTcpSocket *client, const HttpRequest &head,
                   const QByteArray &firstBytes);

  // Whether a machine answers with the key it was given: its /system,
  // asked from here. Answered when it has answered, or not in five seconds.
  void testNode(QTcpSocket *socket, const QString &id);

  // A file sent from the browser's machine, taken as it arrives and set
  // down on disk rather than held in memory -- a film does not fit in a
  // request buffer -- and then moved up to the remote as a transfer job.
  // See RemoteOps::UploadReceived.
  struct Receiving {
    class QFile *file = nullptr;
    QString folder;      // the staging folder made for this one file
    QString remote;
    QString into;        // the folder on the remote
    qint64 remaining = 0;
    bool done = false;
  };
  bool startReceiving(QTcpSocket *socket, const HttpRequest &head,
                      const QByteArray &firstBytes);
  void receiveMore(QTcpSocket *socket, const QByteArray &bytes);
  void dropReceiving(QTcpSocket *socket);
  QHash<QTcpSocket *, Receiving> mReceiving;

  // Streams nobody is playing, stopped. A stream is a process and an open
  // address, and one left behind -- a tab closed, a player quit -- went on
  // being both until somebody remembered to press Stop. Every play passes
  // through relayStream(), so it is known here whether anyone is.
  struct StreamUse {
    int open = 0;       // players connected right now
    QDateTime last;     // when anything last went through, or it started
  };
  void watchStream(const QString &requestId);
  void stopIdleStreams();
  QHash<QString, StreamUse> mStreams;
  QTimer *mStreamWatch = nullptr;
  void broadcast(const QString &event, const QJsonObject &data);

  // Connects to the things worth telling anyone about. Done once, when the
  // first listener arrives, rather than at start(): a daemon nobody is
  // watching should not be formatting JSON for nobody.
  void watchWhatHappens();

  QTcpServer *mServer = nullptr;
  QList<QTcpSocket *> mListeners;
  QTimer *mHeartbeat = nullptr;
  bool mWatching = false;
  bool mShutdownAllowed = false;
  bool mShutdownPending = false;
};
