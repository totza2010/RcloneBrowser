#pragma once

// Orchestration (L1): the other machines this one can be a hub for.
//
// A hub is a door, not a store. Each machine keeps running its own transfers
// on its own files and keeps its own history; the hub only knows where each
// one is and the key that opens it, and hands a browser's requests on to it
// under /n/<id>/ (see ApiServer::relayToNode). That is how several machines
// are reached from one address with one sign-in. See docs/WEB-API-PLAN.md,
// "ศูนย์กลาง", H2.
//
// The key is another machine's, and an administrator's: whoever reads it can
// do anything there. It is kept protected for this user on Windows (DPAPI),
// never sent back by the API and never written to a log. Elsewhere it is
// kept as it is, in the settings file only this user can read.
//
// "local" is not stored: it is this machine, reached the same way as the
// others so the page need not know which one it is talking to.

#include <QDateTime>
#include <QObject>
#include <functional>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QUrl>

namespace HubNodes {

struct Node {
  QString id;    // in the address: /n/<id>/
  QString name;  // what is shown
  QUrl url;      // http(s)://host[:port], nothing after
  QString key;   // the other machine's API key, as it is
  QDateTime added;
  QUrl desktop;  // where its window is streamed (selkies), or empty: H4
};

// The id kept for this machine.
inline const char *kLocal = "local";

QList<Node> List();
// False when there is none by that id.
bool Find(const QString &id, Node *node);

// Each returns false and says why when it cannot: an id already taken or not
// fit for an address, an address that is not http(s)://host[:port], no key.
bool Add(const Node &node, QString *why);
// Changes what is given; an empty name, url or key leaves that one as it is.
bool Update(const QString &id, const QString &name, const QString &url,
            const QString &key, QString *why);
bool Remove(const QString &id);
// The address its window is streamed from (selkies, e.g. http://host:3000),
// as the API address is given; empty forgets it.
bool SetDesktop(const QString &id, const QString &text, QString *why);

// Passes to a machine's window. A browser opening a page or a websocket
// cannot add an Authorization header, so an administrator signed in here is
// given a pass, kept as an HttpOnly cookie, and the window is handed on only
// to a browser that has one. Kept in memory only, for twelve hours, at most
// 64; none of them is ever written down or logged. See ApiServer::relayToNode.
inline const char *kDesktopCookie = "rb_desktop";
QString IssueDesktopPass();
bool AcceptsDesktopPass(const QString &pass);
// Forgets every pass. Tests.
void ForgetDesktopPasses();

// Whether a machine answers with the key it was given: its /api/v1/system,
// asked from here. `done` is called once, within about five seconds -- not
// at all if `context` goes first -- with 200 and what it said, 404 when there
// is no such machine, or 502 and why not.
using Tested = std::function<void(int status, const QString &why, const QJsonObject &system)>;
void Test(const QString &id, QObject *context, const Tested &done);

// What the API says of one: everything but the key, and whether it has one.
QJsonObject Describe(const Node &node);

// Whether an id can be used in an address: lower-case letters, digits and
// '-', up to 32, not starting with '-'.
bool IsFitId(const QString &id);
// The address as it is kept, or an empty url and why not.
QUrl Address(const QString &text, QString *why);

// Forgets what was read, so the next call reads the settings again. Tests.
void Reload();

} // namespace HubNodes
