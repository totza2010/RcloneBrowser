#include "hub_nodes.h"
#include "utils.h"

#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRandomGenerator>
#include <QHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSettings>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dpapi.h>
#endif

namespace HubNodes {

namespace {

const char *const kSetting = "Settings/hubNodes";

QList<Node> gNodes;
bool gLoaded = false;

// Passes to a window, and when each stops being one.
QHash<QString, QDateTime> gPasses;
constexpr int kPassHours = 12;
constexpr int kMostPasses = 64;

// The key, kept so that only this user on this machine can turn it back.
// "dpapi:" and base64 on Windows; "plain:" and the key elsewhere, where the
// settings file itself is what keeps it from others.
QString protect(const QString &key) {
#ifdef Q_OS_WIN
  const QByteArray plain = key.toUtf8();
  DATA_BLOB in{DWORD(plain.size()),
               reinterpret_cast<BYTE *>(const_cast<char *>(plain.data()))};
  DATA_BLOB out{};
  if (CryptProtectData(&in, L"rclone-browser hub", nullptr, nullptr, nullptr,
                       CRYPTPROTECT_UI_FORBIDDEN, &out)) {
    const QByteArray sealed(reinterpret_cast<const char *>(out.pbData),
                            int(out.cbData));
    LocalFree(out.pbData);
    return QStringLiteral("dpapi:") + QString::fromLatin1(sealed.toBase64());
  }
#endif
  return QStringLiteral("plain:") + key;
}

QString unprotect(const QString &kept) {
  if (kept.startsWith(QLatin1String("plain:"))) {
    return kept.mid(6);
  }
#ifdef Q_OS_WIN
  if (kept.startsWith(QLatin1String("dpapi:"))) {
    QByteArray sealed = QByteArray::fromBase64(kept.mid(6).toLatin1());
    DATA_BLOB in{DWORD(sealed.size()), reinterpret_cast<BYTE *>(sealed.data())};
    DATA_BLOB out{};
    if (CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr,
                           CRYPTPROTECT_UI_FORBIDDEN, &out)) {
      const QString key = QString::fromUtf8(
          reinterpret_cast<const char *>(out.pbData), int(out.cbData));
      LocalFree(out.pbData);
      return key;
    }
  }
#endif
  // Sealed by another user or another machine, or not understood: no key,
  // rather than a wrong one sent somewhere.
  return QString();
}

void load() {
  if (gLoaded) {
    return;
  }
  gLoaded = true;
  gNodes.clear();
  const QJsonArray stored =
      QJsonDocument::fromJson(GetSettings()->value(kSetting).toString().toUtf8())
          .array();
  for (const QJsonValue &value : stored) {
    const QJsonObject object = value.toObject();
    Node node;
    node.id = object.value(QStringLiteral("id")).toString();
    node.name = object.value(QStringLiteral("name")).toString();
    node.url = QUrl(object.value(QStringLiteral("url")).toString());
    node.key = unprotect(object.value(QStringLiteral("key")).toString());
    node.desktop = QUrl(object.value(QStringLiteral("desktop")).toString());
    node.added = QDateTime::fromString(
        object.value(QStringLiteral("added")).toString(), Qt::ISODate);
    if (IsFitId(node.id) && node.url.isValid()) {
      gNodes.append(node);
    }
  }
}

void save() {
  QJsonArray stored;
  for (const Node &node : gNodes) {
    QJsonObject object;
    object.insert(QStringLiteral("id"), node.id);
    object.insert(QStringLiteral("name"), node.name);
    object.insert(QStringLiteral("url"), node.url.toString());
    object.insert(QStringLiteral("key"), protect(node.key));
    if (!node.desktop.isEmpty()) {
      object.insert(QStringLiteral("desktop"), node.desktop.toString());
    }
    object.insert(QStringLiteral("added"), node.added.toString(Qt::ISODate));
    stored.append(object);
  }
  auto settings = GetSettings();
  settings->setValue(
      kSetting,
      QString::fromUtf8(QJsonDocument(stored).toJson(QJsonDocument::Compact)));
  settings->sync();
}

int indexOf(const QString &id) {
  for (int i = 0; i < gNodes.size(); ++i) {
    if (gNodes.at(i).id == id) {
      return i;
    }
  }
  return -1;
}

void say(QString *why, const QString &reason) {
  if (why != nullptr) {
    *why = reason;
  }
}

} // namespace

bool IsFitId(const QString &id) {
  static const QRegularExpression fit(QStringLiteral("^[a-z0-9][a-z0-9-]{0,31}$"));
  return fit.match(id).hasMatch();
}

QUrl Address(const QString &text, QString *why) {
  QUrl url(text.trimmed(), QUrl::StrictMode);
  const QString scheme = url.scheme().toLower();
  if (!url.isValid() || (scheme != QLatin1String("http") &&
                         scheme != QLatin1String("https")) ||
      url.host().isEmpty()) {
    say(why, QStringLiteral("the address is http://host:port or https://host"));
    return QUrl();
  }
  // Nothing after the machine: the hub puts the path on itself, and a path
  // here would be a second prefix nobody would think to look for.
  if (!url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment() ||
      (url.path() != QLatin1String("/") && !url.path().isEmpty())) {
    say(why, QStringLiteral("only the machine and port: no path, user or query"));
    return QUrl();
  }
  url.setPath(QString());
  url.setScheme(scheme);
  return url;
}

QList<Node> List() {
  load();
  return gNodes;
}

bool Find(const QString &id, Node *node) {
  load();
  const int at = indexOf(id);
  if (at < 0) {
    return false;
  }
  if (node != nullptr) {
    *node = gNodes.at(at);
  }
  return true;
}

bool Add(const Node &given, QString *why) {
  load();
  Node node = given;
  if (!IsFitId(node.id)) {
    say(why, QStringLiteral("an id is lower-case letters, digits and '-', up to 32"));
    return false;
  }
  if (node.id == QLatin1String(kLocal) || indexOf(node.id) >= 0) {
    say(why, QStringLiteral("there is already a machine called %1").arg(node.id));
    return false;
  }
  QString wrong;
  node.url = Address(node.url.toString(), &wrong);
  if (node.url.isEmpty()) {
    say(why, wrong);
    return false;
  }
  if (node.key.trimmed().isEmpty()) {
    say(why, QStringLiteral("a key of that machine is needed (its Settings, API keys)"));
    return false;
  }
  node.key = node.key.trimmed();
  if (!node.desktop.isEmpty()) {
    node.desktop = Address(node.desktop.toString(), &wrong);
    if (node.desktop.isEmpty()) {
      say(why, QStringLiteral("the desktop address: ") + wrong);
      return false;
    }
  }
  if (node.name.trimmed().isEmpty()) {
    node.name = node.id;
  }
  node.added = QDateTime::currentDateTime();
  gNodes.append(node);
  save();
  return true;
}

bool Update(const QString &id, const QString &name, const QString &url,
            const QString &key, QString *why) {
  load();
  const int at = indexOf(id);
  if (at < 0) {
    say(why, QStringLiteral("there is no such machine"));
    return false;
  }
  Node node = gNodes.at(at);
  if (!url.isEmpty()) {
    QString wrong;
    node.url = Address(url, &wrong);
    if (node.url.isEmpty()) {
      say(why, wrong);
      return false;
    }
  }
  if (!name.trimmed().isEmpty()) {
    node.name = name.trimmed();
  }
  if (!key.trimmed().isEmpty()) {
    node.key = key.trimmed();
  }
  gNodes[at] = node;
  save();
  return true;
}

bool Remove(const QString &id) {
  load();
  const int at = indexOf(id);
  if (at < 0) {
    return false;
  }
  gNodes.removeAt(at);
  save();
  return true;
}

bool SetDesktop(const QString &id, const QString &text, QString *why) {
  load();
  const int at = indexOf(id);
  if (at < 0) {
    say(why, QStringLiteral("there is no such machine"));
    return false;
  }
  QUrl desktop;
  if (!text.trimmed().isEmpty()) {
    QString wrong;
    desktop = Address(text, &wrong);
    if (desktop.isEmpty()) {
      say(why, QStringLiteral("the desktop address: ") + wrong);
      return false;
    }
  }
  gNodes[at].desktop = desktop;
  save();
  return true;
}

QString IssueDesktopPass() {
  const QDateTime now = QDateTime::currentDateTimeUtc();
  for (auto it = gPasses.begin(); it != gPasses.end();) {
    it = it.value() <= now ? gPasses.erase(it) : std::next(it);
  }
  while (gPasses.size() >= kMostPasses) {
    auto oldest = gPasses.begin();
    for (auto it = gPasses.begin(); it != gPasses.end(); ++it) {
      if (it.value() < oldest.value()) {
        oldest = it;
      }
    }
    gPasses.erase(oldest);
  }
  QByteArray random(32, Qt::Uninitialized);
  QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(random.data()),
                                        random.size() / int(sizeof(quint32)));
  const QString pass = QString::fromLatin1(
      random.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
  gPasses.insert(pass, now.addSecs(kPassHours * 3600));
  return pass;
}

bool AcceptsDesktopPass(const QString &pass) {
  if (pass.isEmpty()) {
    return false;
  }
  const auto found = gPasses.constFind(pass);
  return found != gPasses.constEnd() && found.value() > QDateTime::currentDateTimeUtc();
}

void ForgetDesktopPasses() { gPasses.clear(); }

void Test(const QString &id, QObject *context, const Tested &done) {
  Node node;
  if (!Find(id, &node)) {
    done(404, QStringLiteral("there is no such machine"), QJsonObject());
    return;
  }
  auto *manager = new QNetworkAccessManager(context);
  QNetworkRequest asked(node.url.resolved(QUrl(QStringLiteral("/api/v1/system"))));
  asked.setRawHeader("Authorization", "Bearer " + node.key.toUtf8());
  asked.setTransferTimeout(5000);
  QNetworkReply *reply = manager->get(asked);
  QObject::connect(reply, &QNetworkReply::finished, manager, [reply, manager, done]() {
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 200) {
      done(200, QString(), QJsonDocument::fromJson(reply->readAll()).object());
    } else {
      done(502,
           status == 401 || status == 403
               ? QStringLiteral("it answered, and refused the key")
           : reply->error() == QNetworkReply::OperationCanceledError
               ? QStringLiteral("it did not answer in five seconds")
               : QStringLiteral("it did not answer: %1").arg(reply->errorString()),
           QJsonObject());
    }
    reply->deleteLater();
    manager->deleteLater();
  });
}

QJsonObject Describe(const Node &node) {
  QJsonObject object;
  object.insert(QStringLiteral("id"), node.id);
  object.insert(QStringLiteral("name"), node.name);
  object.insert(QStringLiteral("url"), node.url.toString());
  object.insert(QStringLiteral("hasKey"), !node.key.isEmpty());
  object.insert(QStringLiteral("added"), node.added.toString(Qt::ISODate));
  object.insert(QStringLiteral("path"), QStringLiteral("/n/%1/").arg(node.id));
  object.insert(QStringLiteral("desktop"), node.desktop.toString());
  object.insert(QStringLiteral("desktopPath"),
                node.desktop.isEmpty() ? QJsonValue()
                                       : QJsonValue(QStringLiteral("/n/%1/desktop/").arg(node.id)));
  return object;
}

void Reload() { gLoaded = false; }

} // namespace HubNodes
