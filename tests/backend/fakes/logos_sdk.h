#pragma once

// Stands in for the logos_sdk.h the builder generates: the typed clients the backend calls,
// answered by the test instead of zcash_wallet_backend and intents_module, so
// tests/backend/backend_test.cpp drives the backend's slots with no Basecamp and no wallet.

#include <cstdint>
#include <functional>
#include <string>

#include <QEventLoop>
#include <QHash>
#include <QObject>
#include <QList>
#include <QString>
#include <QTimer>
#include <QVariant>

struct Timeout {
    Timeout() = default;
    explicit Timeout(int ms) : ms(ms) {}
    int ms = 20000;
};

namespace logos {
struct CallError {
    std::string code, message, origin;
    bool ok() const { return code.empty(); }
};
template <typename T>
struct AsyncResult {
    T value{};
    CallError error;
    bool ok() const { return error.ok(); }
};
enum class SubStatus { Armed, Lost, Abandoned };
}  // namespace logos

// zcash_wallet_backend. Every call is recorded; `answers` answers a method, else {"ok":true}
// (wallet_status: no wallet open). A sync call that gets no reply returns "", as the generated
// client does. An answer may wait in a nested event loop, as a real call does: timers fire and
// other slots run meanwhile. `inFlight` counts the calls of a method out at once.
class FakeWalletBackend {
public:
    struct Call {
        QString method;
        QVariantList args;
    };
    QList<Call> calls;
    QHash<QString, std::function<QString(const QVariantList &)>> answers;
    // Methods an older backend doesn't know: called by name, they answer unknown_method.
    QStringList unknown;
    QHash<QString, int> inFlight, mostInFlight;

    int count(const QString &method) const {
        int n = 0;
        for (const Call &c : calls) n += c.method == method;
        return n;
    }
    void answer(const QString &method, const QString &reply) {
        answers[method] = [reply](const QVariantList &) { return reply; };
    }
    // Answers `reply` after `ms` in a nested event loop; `meanwhile` runs inside it first.
    void slow(const QString &method, int ms, std::function<QString()> reply, std::function<void()> meanwhile = {}) {
        answers[method] = [ms, reply, meanwhile](const QVariantList &) {
            if (meanwhile) meanwhile();
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
            return reply();
        };
    }

    QString wallet_status() { return call("wallet_status"); }
    QString list_networks() { return call("list_networks"); }
    QString list_wallets() { return call("list_wallets"); }
    QString sync_status() { return call("sync_status"); }
    QString balances() { return call("balances"); }
    QString receive_info() { return call("receive_info"); }
    QString servers() { return call("servers"); }
    QString server_health() { return call("server_health"); }
    QString history(int page) { return call("history", {page}); }
    QString set_active_network(const QString &n) { return call("set_active_network", {n}); }
    QString job_status(const QString &id) { return call("job_status", {id}); }
    QString open_wallet(const QString &name, const QString &pw) { return call("open_wallet", {name, pw}); }
    QString create_wallet(const QString &name, const QString &pw) { return call("create_wallet", {name, pw}); }
    QString restore_wallet(const QString &p) { return call("restore_wallet", {p}); }
    QString change_password(const QString &o, const QString &n) { return call("change_password", {o, n}); }
    QString close_wallet() { return call("close_wallet"); }
    QString reveal_seed(const QString &pw) { return call("reveal_seed", {pw}); }
    QString export_viewing_key(const QString &pw) { return call("export_viewing_key", {pw}); }
    QString prepare_send(const QString &r) { return call("prepare_send", {r}); }
    QString prepare_shielding(const QString &a) { return call("prepare_shielding", {a}); }
    QString list_sends() { return call("list_sends"); }
    QString send_status(const QString &id) { return call("send_status", {id}); }
    QString approve_send(const QString &id, const QString &pw) { return call("approve_send", {id, pw}); }
    QString cancel_send(const QString &id) { return call("cancel_send", {id}); }
    void migration_statusAsync(std::function<void(QString)> cb, Timeout = {}) { later("migration_status", {}, cb); }
    QString prepare_migration(const QString &mode) { return call("prepare_migration", {mode}); }
    QString approve_migration(const QString &id, const QString &digest, const QString &pw) {
        return call("approve_migration", {id, digest, pw});
    }
    QString pause_migration() { return call("pause_migration"); }
    QString resume_migration() { return call("resume_migration"); }
    QString cancel_migration() { return call("cancel_migration"); }
    QString address_valid(const QString &a) { return call("address_valid", {a}); }
    QString new_address() { return call("new_address"); }
    QString set_proxy(const QString &c) { return call("set_proxy", {c}); }
    QString set_servers(const QString &l) { return call("set_servers", {l}); }
    void watch_serversAsync(bool on, std::function<void(QString)> cb, Timeout = {}) { later("watch_servers", {on}, cb); }
    QString set_local_node(bool on) { return call("set_local_node", {on}); }
    void local_nodeAsync(std::function<void(QString)> cb, Timeout = {}) { later("local_node", {}, cb); }

    void onWallet_state_changed(std::function<void(QString)> cb) { walletStateChanged = std::move(cb); }
    void onSync_progress(std::function<void(QString)> cb) { syncProgress = std::move(cb); }
    void onBalance_changed(std::function<void(QString)> cb) { balanceChanged = std::move(cb); }
    void onServer_health_changed(std::function<void(QString)> cb) { serverHealthChanged = std::move(cb); }
    void onJob_finished(std::function<void(QString, QString)> cb) { jobFinished = std::move(cb); }
    void onMigration_changed(std::function<void(QString)> cb) { migrationChanged = std::move(cb); }
    void onSend_status_changed(std::function<void(QString, QString)> cb) { sendStatusChanged = std::move(cb); }
    std::function<void(QString)> walletStateChanged, syncProgress, balanceChanged, serverHealthChanged, migrationChanged;
    std::function<void(QString, QString)> jobFinished, sendStatusChanged;

    // What a by-name call (logos_qt_lp_bridge.h) reaches.
    QString call(const QString &method, const QVariantList &args = {}) {
        calls.push_back({method, args});
        const int now = ++inFlight[method];
        if (now > mostInFlight.value(method)) mostInFlight[method] = now;
        const auto it = answers.constFind(method);
        QString reply;
        if (it != answers.constEnd()) reply = (*it)(args);
        else if (method == QLatin1String("wallet_status")) reply = QStringLiteral("{\"ok\":true,\"open\":false}");
        else reply = QStringLiteral("{\"ok\":true}");
        --inFlight[method];
        return reply;
    }

    // Replies still on their way are dropped with the fake, before they reach a deleted backend.
    QObject ctx;

private:
    void later(const QString &method, const QVariantList &args, std::function<void(QString)> cb) {
        const QString reply = call(method, args);
        QTimer::singleShot(0, &ctx, [cb, reply] { cb(reply); });
    }
};

// intents_module, as bound by bind_intents(). Every respond is recorded; `replies` says, in turn,
// what each gets back: taken, refused (it no longer waits for the delivery), a call that failed
// (no reply in time), or one of those held until release() lets it through. Once they run out,
// it is taken. A request is refused as unavailable, its call fails, or its reply is held, as
// `requestReplies` says.
// Replies arrive from the event loop.
class FakeIntents {
public:
    enum Reply { Take, Refuse, Fail, Hold, HoldFail };
    struct Respond {
        QString dispatch;
        bool ok = false;
        QString dataJson, error;
        int timeoutMs = 0;
    };
    QList<Respond> responds;
    QList<Reply> replies;
    QList<Reply> requestReplies;
    QStringList requests;
    QStringList cancels;
    std::function<void(QString)> settled;
    std::function<void(logos::SubStatus, std::uint64_t)> subscription;
    // Replies held back (Hold: taken, HoldFail: no reply), each delivered when released.
    QList<std::function<void()>> held;
    QObject ctx;

    Reply next() { return replies.isEmpty() ? Take : replies.takeFirst(); }
    void release() {
        const auto h = held;
        held.clear();
        for (const auto &f : h) f();
    }
};

class IntentsClient {
public:
    explicit IntentsClient(FakeIntents *f) : f(f) {}
    void onSettled(std::function<void(QString)> cb) { f->settled = std::move(cb); }
    void onSubscriptionStatus(std::function<void(logos::SubStatus, std::uint64_t)> cb) { f->subscription = std::move(cb); }
    void requestAsyncResult(const QString &intent, const QString &, std::function<void(logos::AsyncResult<QString>)> cb, Timeout) {
        f->requests << intent;
        logos::AsyncResult<QString> res;
        const FakeIntents::Reply r = f->requestReplies.isEmpty() ? FakeIntents::Take : f->requestReplies.takeFirst();
        if (r == FakeIntents::Fail)
            res.error = {"timeout", "no reply from intents_module", "intents_module"};
        else if (r == FakeIntents::Refuse)
            res.value = QStringLiteral("{\"ok\":false,\"error\":\"unavailable\"}");
        else
            res.value = QStringLiteral("{\"ok\":true,\"handle\":\"h%1\",\"receipt\":\"r\"}").arg(f->requests.size());
        if (r == FakeIntents::Hold) { f->held << [cb, res] { cb(res); }; return; }
        later([cb, res] { cb(res); });
    }
    void resultAsyncResult(const QString &, const QString &, std::function<void(logos::AsyncResult<QString>)> cb, Timeout) {
        later([cb] { cb({QStringLiteral("{\"ok\":true,\"state\":\"pending\"}"), {}}); });
    }
    void cancelAsync(const QString &handle, const QString &, std::function<void(QString)> cb, Timeout) {
        f->cancels << handle;
        later([cb] { cb(QStringLiteral("{\"ok\":true}")); });
    }
    void cancelAsyncResult(const QString &handle, const QString &, std::function<void(logos::AsyncResult<QString>)> cb, Timeout) {
        f->cancels << handle;
        later([cb] { cb({QStringLiteral("{\"ok\":true}"), {}}); });
    }
    void respondAsyncResult(const QString &dispatch, bool ok, const QString &data, const QString &error,
                            std::function<void(logos::AsyncResult<QString>)> cb, Timeout t) {
        f->responds.push_back({dispatch, ok, data, error, t.ms});
        const FakeIntents::Reply r = f->next();
        logos::AsyncResult<QString> res;
        if (r == FakeIntents::Fail || r == FakeIntents::HoldFail)
            res.error = {"timeout", "no reply from intents_module", "intents_module"};
        else res.value = r == FakeIntents::Refuse ? QStringLiteral("{\"ok\":false}") : QStringLiteral("{\"ok\":true}");
        if (r == FakeIntents::Hold || r == FakeIntents::HoldFail) { f->held << [cb, res] { cb(res); }; return; }
        later([cb, res] { cb(res); });
    }

private:
    FakeIntents *f;
    void later(std::function<void()> fn) { QTimer::singleShot(0, &f->ctx, std::move(fn)); }
};

struct LogosModules {
    FakeWalletBackend zcash_wallet_backend;
    FakeIntents intents;
    // What logos_qt_lp_bridge.h's forTarget() takes: by-name calls reach zcash_wallet_backend.
    FakeWalletBackend *api = &zcash_wallet_backend;
    IntentsClient bind_intents(const QString &) { return IntentsClient(&intents); }
};
