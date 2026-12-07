// What the backend makes of intents_module's replies to its asks, as a table:
// src/eth_wallet_ui_asks.h, which EthWalletUiBackend::askThrough and fetchIntentResult call and
// publish.
//
//   c++ -std=c++17 -fPIC -I../src $(pkg-config --cflags --libs Qt6Core) test_asks.cpp -o /tmp/t && /tmp/t
#include <cstdio>
#include <QJsonDocument>
#include "eth_wallet_ui_asks.h"

namespace {
int failures = 0;

void same(const char *label, const QString &got, const QString &want)
{
    const bool ok = got == want;
    if (!ok) ++failures;
    std::printf("  %s  %-62s got=%s\n", ok ? "PASS" : "FAIL", label, got.toUtf8().constData());
}
QJsonObject obj(const char *json) { return QJsonDocument::fromJson(QByteArray(json)).object(); }
QString str(const QJsonObject &o)
{
    return o.isEmpty() ? QStringLiteral("<nothing>")
                       : QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}
} // namespace

int main()
{
    std::printf("a request taken, then answered\n");
    IntentAsk a;
    IntentAsk::Open was = a.begin(obj(R"({"intent":"evm.accounts.manage"})"));
    same("a first ask withdraws nothing", was.handle, QString());
    same("...and says it is asking, with what it was opened with",
         str(a.state(QStringLiteral("asking"))), QStringLiteral(R"({"intent":"evm.accounts.manage","n":1,"state":"asking"})"));
    IntentAsk::Open stale;
    same("taken: waiting", str(a.requested(1, true, obj(R"({"ok":true,"handle":"h1","receipt":"r1"})"), &stale)),
         QStringLiteral(R"({"intent":"evm.accounts.manage","n":1,"state":"waiting"})"));
    same("...holding its handle", a.handle, QStringLiteral("h1"));
    same("a result while it is pending says nothing", str(a.resulted("h1", true, obj(R"({"ok":true,"state":"pending"})"))),
         QStringLiteral("<nothing>"));
    same("a result for another handle says nothing", str(a.resulted("h9", true, obj(R"({"ok":true,"state":"settled","result":{"ok":true}})"))),
         QStringLiteral("<nothing>"));
    same("settled ok: ok, with the provider's data",
         str(a.resulted("h1", true, obj(R"({"ok":true,"state":"settled","result":{"ok":true,"data":{"x":1}}})"))),
         QStringLiteral(R"({"data":{"x":1},"intent":"evm.accounts.manage","n":1,"state":"ok"})"));
    same("...once: the same settled again says nothing",
         str(a.resulted("h1", true, obj(R"({"ok":true,"state":"settled","result":{"ok":true}})"))), QStringLiteral("<nothing>"));

    std::printf("\nrefusals, in intents_module's own codes\n");
    IntentAsk b;
    b.begin();
    same("not_declared in the request's own reply", str(b.requested(1, true, obj(R"({"ok":false,"error":"not_declared"})"), &stale)),
         QStringLiteral(R"({"error":"not_declared","n":1,"state":"error"})"));
    b.begin();
    same("intents_module not answering the request: failed", str(b.requested(2, false, QJsonObject(), &stale)),
         QStringLiteral(R"({"error":"failed","n":2,"state":"error"})"));
    b.begin();
    b.requested(3, true, obj(R"({"ok":true,"handle":"h3","receipt":"r3"})"), &stale);
    same("settled refused: the provider's code",
         str(b.resulted("h3", true, obj(R"({"ok":true,"state":"settled","result":{"ok":false,"error":"unavailable"}})"))),
         QStringLiteral(R"({"error":"unavailable","n":3,"state":"error"})"));
    b.begin();
    b.requested(4, true, obj(R"({"ok":true,"handle":"h4","receipt":"r4"})"), &stale);
    same("a handle intents_module forgot (it restarted): failed, once",
         str(b.resulted("h4", true, obj(R"({"ok":false,"error":"unknown_handle"})"))),
         QStringLiteral(R"({"error":"failed","n":4,"state":"error"})"));
    same("...and nothing after", str(b.resulted("h4", true, obj(R"({"ok":false,"error":"unknown_handle"})"))), QStringLiteral("<nothing>"));

    std::printf("\nintents_module started over (a new subscription generation)\n");
    IntentAsk r;
    r.begin(obj(R"({"intent":"evm.rpc.configure"})"));
    r.requested(1, true, obj(R"({"ok":true,"handle":"h1","receipt":"r1"})"), &stale);
    same("a waiting request: failed", str(r.restarted()),
         QStringLiteral(R"({"error":"failed","intent":"evm.rpc.configure","n":1,"state":"error"})"));
    same("...once", str(r.restarted()), QStringLiteral("<nothing>"));
    same("...and a late settled for it says nothing",
         str(r.resulted("h1", true, obj(R"({"ok":true,"state":"settled","result":{"ok":true}})"))), QStringLiteral("<nothing>"));
    r.begin();
    same("one still being asked: left to its own reply", str(r.restarted()), QStringLiteral("<nothing>"));
    same("...which is still taken", str(r.requested(2, true, obj(R"({"ok":true,"handle":"h2","receipt":"r2"})"), &stale)),
         QStringLiteral(R"({"n":2,"state":"waiting"})"));
    IntentAsk idle;
    same("nothing asked: nothing", str(idle.restarted()), QStringLiteral("<nothing>"));

    std::printf("\na newer ask replaces an older one: the older is withdrawn and never answered here\n");
    IntentAsk c;
    c.begin();
    c.requested(1, true, obj(R"({"ok":true,"handle":"h1","receipt":"r1"})"), &stale);
    was = c.begin();
    same("the open request is handed back to withdraw", was.handle + QLatin1Char('/') + was.receipt, QStringLiteral("h1/r1"));
    same("its late result says nothing", str(c.resulted("h1", true, obj(R"({"ok":true,"state":"settled","result":{"ok":true}})"))),
         QStringLiteral("<nothing>"));
    IntentAsk d;
    d.begin();
    d.begin();
    stale = {};
    same("a request reply for the replaced ask says nothing",
         str(d.requested(1, true, obj(R"({"ok":true,"handle":"hx","receipt":"rx"})"), &stale)), QStringLiteral("<nothing>"));
    same("...and names its handle, to withdraw too", stale.handle, QStringLiteral("hx"));
    same("the newest ask is still answered", str(d.requested(2, true, obj(R"({"ok":true,"handle":"hy","receipt":"ry"})"), &stale)),
         QStringLiteral(R"({"n":2,"state":"waiting"})"));
    was = d.drop();
    same("dropped (the send it was about settled): handed back to withdraw", was.handle, QStringLiteral("hy"));
    same("...and its result says nothing", str(d.resulted("hy", true, obj(R"({"ok":true,"state":"settled","result":{"ok":false,"error":"timeout"}})"))),
         QStringLiteral("<nothing>"));

    std::printf("\nthe codes after which no signer shows the request: the send waiting on it is withdrawn\n");
    for (const char *code : {"bad_request", "not_declared"})
        same(code, intentPathIsClosed(QString::fromUtf8(code)) ? QStringLiteral("closed") : QStringLiteral("open"), QStringLiteral("closed"));
    std::printf("...and the ones that leave it approvable in the Signer: `timeout` (it was shown)\n");
    for (const char *code : {"timeout", "unavailable", "cancelled", "failed"})
        same(code, intentPathIsClosed(QString::fromUtf8(code)) ? QStringLiteral("closed") : QStringLiteral("open"), QStringLiteral("open"));

    std::printf("\nRESULT: %s\n", failures ? "FAILURES" : "ALL PASS");
    return failures ? 1 : 0;
}
