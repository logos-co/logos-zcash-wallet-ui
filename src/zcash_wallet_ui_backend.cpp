#include "zcash_wallet_ui_backend.h"

#include <algorithm>
#include <utility>

#include <QDateTime>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUrl>

#include <nlohmann/json.hpp>

#include "logos_qt_lp_bridge.h"
#include "logos_sdk.h"
#include "qrcodegen.hpp"

namespace {
QJsonObject parse(const QString &s) { return QJsonDocument::fromJson(s.toUtf8()).object(); }
QString compact(const QJsonValue &v) {
    if (v.isArray()) return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
    if (v.isObject()) return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    return {};
}
QString stripOk(const QString &reply) { QJsonObject o = parse(reply); o.remove("ok"); return compact(o); }

constexpr qint64 kZatPerZec = 100000000;
constexpr qint64 kMaxZat = 21000000 * kZatPerZec;
constexpr int kReadPollMs = 3000;
constexpr int kJobPollMs = 750;
constexpr int kSendPollMs = 700;
constexpr int kHistoryMinGapMs = 10000;
constexpr int kPendingHistoryPollMs = 15000;
// The node module re-checks servers once a minute and says so by event; this poll is the backstop.
constexpr int kHealthPollMs = 30000;
// A live migration moves at most every 30 s and says so by event; this read is the backstop.
constexpr int kMigrationPollMs = 30000;
// A local_node() read lost for this long no longer holds up the next.
constexpr int kLocalNodeReadMs = 10000;
const QString kIntentsModule = QStringLiteral("intents_module");
constexpr int kIntentsCallMs = 10000;
// An answer, or a read of one, whose call got no reply is tried again: this many tries in all,
// waiting this long times the tries so far between them.
constexpr int kAnswerAttempts = 3;
constexpr int kAnswerRetryMs = 2000;
// Each call made as the app closes: short, as the host waits for them only a little while.
constexpr int kUnloadCallMs = 2000;
// logos_host waits 10 s for the close (its kUnloadGraceMs), then tears the backend down. The
// close is done before then, whatever is still out; a try that can't settle by then isn't made.
constexpr int kUnloadBudgetMs = 9000;

// Zatoshis arrive as JSON integers today; accept decimal strings too.
qint64 zat(const QJsonValue &v) { return v.isString() ? v.toString().toLongLong() : v.toInteger(); }

// Up to 8 decimals, trailing zeros trimmed: 123450000 -> "1.2345".
QString zec(qint64 z) {
    const bool negative = z < 0;
    if (negative) z = -z;
    QString out = QString::number(z / kZatPerZec);
    if (const qint64 frac = z % kZatPerZec) {
        QString f = QString::number(frac).rightJustified(8, QLatin1Char('0'));
        while (f.endsWith(QLatin1Char('0'))) f.chop(1);
        out += QLatin1Char('.');
        out += f;
    }
    if (negative) out.prepend(QLatin1Char('-'));
    return out;
}

// A ZEC decimal as zatoshis: digits, at most 8 decimals, above zero, within the supply.
qint64 parseZec(const QString &text, bool *valid) {
    *valid = false;
    const QString s = text.trimmed();
    const int dot = s.indexOf(QLatin1Char('.'));
    const QString whole = dot < 0 ? s : s.left(dot);
    const QString frac = dot < 0 ? QString() : s.mid(dot + 1);
    const auto digits = [](const QString &t) {
        for (const QChar c : t) if (c < QLatin1Char('0') || c > QLatin1Char('9')) return false;
        return true;
    };
    if ((whole.isEmpty() && frac.isEmpty()) || frac.size() > 8 || whole.size() > 8 || !digits(whole) || !digits(frac))
        return 0;
    const qint64 z = whole.toLongLong() * kZatPerZec + frac.leftJustified(8, QLatin1Char('0')).toLongLong();
    if (z <= 0 || z > kMaxZat) return 0;
    *valid = true;
    return z;
}

// Adds an "<key>Zec" display string beside each listed zatoshi field.
void addZec(QJsonObject &o, std::initializer_list<const char *> keys) {
    for (const char *k : keys) {
        const QString key = QString::fromLatin1(k);
        if (o.contains(key)) o.insert(key + QStringLiteral("Zec"), zec(zat(o.value(key))));
    }
}
QJsonArray mapObjects(const QJsonArray &in, std::initializer_list<const char *> keys) {
    QJsonArray out;
    for (const QJsonValue &v : in) { QJsonObject o = v.toObject(); addZec(o, keys); out.append(o); }
    return out;
}

QJsonObject withZec(QJsonObject b) {
    QJsonObject pools = b.value("pools").toObject();
    for (auto it = pools.begin(); it != pools.end(); ++it) {
        QJsonObject p = it.value().toObject();
        const qint64 spendable = zat(p.value("spendable")), total = zat(p.value("total"));
        p.insert("spendableZec", zec(spendable));
        p.insert("pendingZec", zec(total - spendable));
        p.insert("totalZec", zec(total));
        p.insert("uneconomicZec", zec(zat(p.value("uneconomic"))));
        it.value() = p;
    }
    b.insert("pools", pools);
    // `shielded` is the balance Send spends (Ironwood + Sapling); Orchard waits apart to migrate.
    const QJsonObject sh = b.value("shielded").toObject();
    const qint64 spendable = zat(sh.value("spendable")), total = zat(sh.value("total"));
    b.insert("spendPool", QJsonObject{{"spendable", spendable}, {"total", total}, {"pending", total - spendable},
                                      {"spendableZec", zec(spendable)}, {"totalZec", zec(total)},
                                      {"pendingZec", zec(total - spendable)}});
    QJsonObject orchard = b.value("orchardToMigrate").toObject();
    addZec(orchard, {"spendable", "total"});
    b.insert("orchardToMigrate", orchard);
    b.insert("transparentAddresses", mapObjects(b.value("transparentAddresses").toArray(), {"spendable", "total", "uneconomic"}));
    addZec(b, {"total", "shieldingThreshold"});
    return b;
}

QJsonObject sendWithZec(QJsonObject s) {
    QJsonObject p = s.value("preview").toObject();
    if (p.isEmpty()) return s;
    // Totals for the approval line: what is paid, and what shielding moves into the wallet.
    const auto sum = [](const QJsonArray &a) {
        qint64 t = 0;
        for (const QJsonValue &v : a) t += zat(v.toObject().value("amount"));
        return t;
    };
    p.insert("recipientsTotalZec", zec(sum(p.value("recipients").toArray())));
    p.insert("changeTotalZec", zec(sum(p.value("change").toArray())));
    p.insert("recipients", mapObjects(p.value("recipients").toArray(), {"amount"}));
    p.insert("change", mapObjects(p.value("change").toArray(), {"amount"}));
    QJsonObject spent = p.value("spentFrom").toObject();
    for (auto it = spent.begin(); it != spent.end(); ++it) it.value() = zec(zat(it.value()));
    p.insert("spentFromZec", spent);
    addZec(p, {"fee", "amountMadePublic"});
    s.insert("preview", p);
    return s;
}

QJsonObject historyWithZec(QJsonObject h) {
    QJsonArray rows;
    for (const QJsonValue &v : h.value("rows").toArray()) {
        QJsonObject r = v.toObject();
        addZec(r, {"delta", "fee", "amountMadePublic", "sentToOthers", "sentToSelf", "shielded"});
        r.insert("to", mapObjects(r.value("to").toArray(), {"amount"}));
        r.insert("toSelf", mapObjects(r.value("toSelf").toArray(), {"amount"}));
        r.insert("from", mapObjects(r.value("from").toArray(), {"amount"}));
        rows.append(r);
    }
    h.insert("rows", rows);
    return h;
}

bool liveSend(const QString &state) { return state == "preparing" || state == "previewed" || state == "signing"; }

QJsonObject planWithZec(QJsonObject p) {
    addZec(p, {"migrating", "feeTotal", "remainder"});
    QJsonArray amounts;
    for (const QJsonValue &v : p.value("amountsMadePublic").toArray()) amounts.append(zec(zat(v)));
    p.insert("amountsMadePublicZec", amounts);
    return p;
}

QJsonObject migrationWithZec(QJsonObject m) {
    m.remove("ok");
    addZec(m, {"totalInput", "migratable", "migrated"});
    return m;
}

// Every approval error but a wrong password reached the wallet thread, which drops the plan.
bool planConsumed(const QString &error) { return !error.contains(QLatin1String("password"), Qt::CaseInsensitive); }
}

void ZcashWalletUiBackend::say(const QString &line) {
    const QString cur = lastError();
    if (cur.isEmpty()) { setLastError(line); return; }
    // The read poll repeats a lasting failure every 3 s; say it once.
    if (cur.split(QLatin1Char('\n')).contains(line)) return;
    setLastError(cur + QLatin1Char('\n') + line);
}

// A read that succeeds again takes its earlier failure off the error line.
void ZcashWalletUiBackend::unsay(const QString &context) {
    if (context.isEmpty() || lastError().isEmpty()) return;
    const QString prefix = context + QStringLiteral(": ");
    QStringList lines = lastError().split(QLatin1Char('\n'));
    lines.erase(std::remove_if(lines.begin(), lines.end(),
                               [&prefix](const QString &l) { return l.startsWith(prefix); }),
                lines.end());
    setLastError(lines.join(QLatin1Char('\n')));
}

bool ZcashWalletUiBackend::ok(const QString &reply, const QString &context) {
    const QJsonObject o = parse(reply);
    if (o.value("ok").toBool()) { unsay(context); return true; }
    QString e = o.value("error").toString();
    if (e.isEmpty()) e = QStringLiteral("the wallet backend did not answer");
    say(context.isEmpty() ? e : QStringLiteral("%1: %2").arg(context, e));
    return false;
}

bool ZcashWalletUiBackend::walletOpen() const { return parse(statusJson()).value("open").toBool(); }

void ZcashWalletUiBackend::clearAndRefresh() {
    setLastError({});
    refresh();
}

void ZcashWalletUiBackend::onContextReady() {
    QObject::connect(&m_readPoll, &QTimer::timeout, [this] {
        const quint64 wallet = m_walletGen;
        loadStatus(true);
        // Opened or switched elsewhere and the event was missed: Receive and the migration would
        // stay empty until a refresh. The rest of this tick reads the others.
        if (m_walletGen != wallet && walletOpen()) {
            loadReceive(true);
            loadMigration();
        }
        loadSync(true);
        loadBalances(true);
        if (!m_healthReadAge.isValid() || m_healthReadAge.elapsed() >= kHealthPollMs) loadServerHealth(true);
        // A first read lost to a backend not up yet would skip the first-run choice.
        if (torUseJson().isEmpty() && !m_torUseUnknown) loadTorUse(true);
        // Same for the wallet list, networks and servers (logos-basecamp#558): read until they answer.
        if (!walletsKnown() || !m_networksKnown) loadRegistry(true);
        if (serversJson().isEmpty()) loadServers(true);
        if (migrationLive() && (!m_migrationReadAge.isValid() || m_migrationReadAge.elapsed() >= kMigrationPollMs))
            loadMigration();
        syncHistoryToHeight();
    });
    QObject::connect(&m_jobPoll, &QTimer::timeout, [this] { pollJob(); });
    // intents_module has given up on the unlock on screen: nobody waits for its answer any more.
    // Woken early, nothing is dropped, and answerUnlocks() waits for the rest.
    m_unlockExpiry.setSingleShot(true);
    m_unlockExpiry.setTimerType(Qt::PreciseTimer);
    QObject::connect(&m_unlockExpiry, &QTimer::timeout, [this] {
        const bool dropped = m_unlocks.expire(unlockNow());
        if (dropped) qInfo().noquote() << "zcash_wallet_ui: zcash.wallet.unlock dropped: intents_module gave up on it";
        answerUnlocks({});
        if (dropped) release();
    });
    // A request this app asked settled: its result is read off the event's stack.
    modules().bind_intents(kIntentsModule).onSettled([this](const QString &handle) {
        QTimer::singleShot(0, this, [this, handle] { fetchAskResult(handle); });
    });
    // Armed again: intents_module started over. Abandoned: it went away for good. Either way
    // nothing it held settles.
    modules().bind_intents(kIntentsModule).onSubscriptionStatus([this](logos::SubStatus status, std::uint64_t generation) {
        if ((status == logos::SubStatus::Armed && generation > 1) || status == logos::SubStatus::Abandoned) {
            ++m_intentsEpoch;
            const bool gone = status == logos::SubStatus::Abandoned;
            QTimer::singleShot(0, this, [this, gone] { intentsRestarted(gone); });
        }
    });
    QObject::connect(&m_sendPoll, &QTimer::timeout, [this] { pollSend(); });
    QObject::connect(&m_migrationJobPoll, &QTimer::timeout, [this] { pollMigrationJob(); });
    // Subscribe, then reconcile. Never call out from an event callback: it runs on the IPC
    // read stack and would block the thread delivering its own reply.
    auto &b = modules().zcash_wallet_backend;
    b.onWallet_state_changed([this](QString) { QTimer::singleShot(0, this, [this] { refresh(); }); });
    b.onSync_progress([this](QString) { QTimer::singleShot(0, this, [this] { loadSync(true); }); });
    // A paid transparent address rotates out, so Receive follows the balance.
    b.onBalance_changed([this](QString) {
        QTimer::singleShot(0, this, [this] { loadBalances(true); loadReceive(true); syncHistoryToHeight(); });
    });
    // The payload is server_health()'s full reply for the backend's active network.
    b.onServer_health_changed([this](QString payload) {
        QTimer::singleShot(0, this, [this, payload] {
            const QJsonObject o = parse(payload);
            if (!o.value("ok").toBool()) { loadServerHealth(true); return; }
            if (o.value("network").toString() != parse(networksJson()).value("active").toString()) return;
            setServerHealthJson(stripOk(payload));
            m_healthReadAge.restart();
        });
    });
    b.onJob_finished([this](QString id, QString) {
        QTimer::singleShot(0, this, [this, id] {
            if (id == pendingJobId()) pollJob();
            else if (id == m_migrationJobId) pollMigrationJob();
        });
    });
    b.onMigration_changed([this](QString payload) {
        QTimer::singleShot(0, this, [this, payload] { applyMigrationEvent(payload); });
    });
    b.onSend_status_changed([this](QString id, QString state) {
        QTimer::singleShot(0, this, [this, id, state] {
            if (id == sendRequestId()) { pollSend(); return; }
            // A send another module asked for comes here for approval, unless one is on screen.
            const QString cur = parse(sendStatusJson()).value("state").toString();
            const bool free = sendRequestId().isEmpty() || (!liveSend(cur) && cur != "unknown");
            if (free && (state == "preparing" || state == "previewed")) adoptSend(id);
        });
    });
    m_readPoll.start(kReadPollMs);
    refresh();
    recoverSend();
}

// Does not clear lastError: it runs right after a failed job, and from events.
void ZcashWalletUiBackend::refresh() {
    if (m_unloading) return;
    loadStatus();
    loadRegistry();
    // Before the servers: a driver that waits for them then finds the choice already read.
    loadTorUse();
    loadServers();
    loadServerHealth();
    loadSync();
    loadBalances();
    loadReceive();
    refreshHistory();
    loadMigration();
}

bool ZcashWalletUiBackend::beginRead(ReadKind kind, bool periodic, ReadTicket &ticket) {
    // The app is closing: nothing is read any more.
    if (m_unloading || (periodic && m_readsOut[kind] > 0)) return false;
    ++m_readsOut[kind];
    ticket = {kind, ++m_readSeq[kind], m_readGen, m_walletGen};
    return true;
}

bool ZcashWalletUiBackend::endRead(const ReadTicket &ticket) {
    --m_readsOut[ticket.kind];
    const bool walletRead = ticket.kind == SyncRead || ticket.kind == BalancesRead || ticket.kind == ReceiveRead
                            || ticket.kind == HistoryRead;
    return ticket.n == m_readSeq[ticket.kind] && ticket.gen == m_readGen
           && (!walletRead || ticket.wallet == m_walletGen);
}

void ZcashWalletUiBackend::loadStatus(bool periodic) {
    ReadTicket t;
    if (!beginRead(StatusRead, periodic, t)) return;
    const QString s = modules().zcash_wallet_backend.wallet_status();
    if (!endRead(t) || !ok(s, "status")) return;
    const QJsonObject was = parse(statusJson());
    setStatusJson(stripOk(s));
    const QJsonObject now = parse(statusJson());
    const bool wasOpen = was.value("open").toBool();
    if (wasOpen == now.value("open").toBool() && (!wasOpen || was.value("name") == now.value("name"))) return;
    // Another wallet, or none: the last one's reads still out describe it, not this one.
    ++m_walletGen;
    if (wasOpen) clearWalletReads();
}

// Nothing of a closed wallet may stay on screen for the next one.
void ZcashWalletUiBackend::clearWalletReads() {
    setSyncJson({});
    setBalancesJson({});
    setReceiveJson({});
    setShieldedQrJson({});
    setTransparentQrJson({});
    m_qrShieldedFor.clear();
    m_qrTransparentFor.clear();
    setHistoryJson({});
    setHistoryPage(0);
    m_historyHeight = -1;
    m_historyHasPending = false;
    m_historyReadAge.invalidate();
    // A plan lives in the wallet's thread and is gone with it.
    setMigrationJson({});
    setMigrationError({});
    dropPlan();
}

void ZcashWalletUiBackend::loadRegistry(bool periodic) {
    auto &b = modules().zcash_wallet_backend;
    ReadTicket t;
    if (!beginRead(RegistryRead, periodic, t)) return;
    const QString n = b.list_networks();
    const QString w = m_unloading ? QString() : b.list_wallets();
    if (!endRead(t) || m_unloading) return;
    if (ok(n, "networks")) {
        setNetworksJson(stripOk(n));
        m_networksKnown = true;
    }
    // A failed read keeps the list on screen: it is unread, not empty.
    if (ok(w, "wallets")) {
        setWalletsJson(compact(parse(w).value("wallets")));
        setWalletsKnown(true);
    }
}

void ZcashWalletUiBackend::loadSync(bool periodic) {
    if (!walletOpen()) { setSyncJson({}); return; }
    ReadTicket t;
    if (!beginRead(SyncRead, periodic, t)) return;
    // Fails only while a wallet closes, so it stays off the error line.
    const QJsonObject o = parse(modules().zcash_wallet_backend.sync_status());
    if (!endRead(t)) return;
    setSyncJson(o.value("ok").toBool() ? compact(o.value("sync")) : QString());
}

void ZcashWalletUiBackend::loadBalances(bool periodic) {
    if (!walletOpen()) { setBalancesJson({}); return; }
    ReadTicket t;
    if (!beginRead(BalancesRead, periodic, t)) return;
    const QString r = modules().zcash_wallet_backend.balances();
    if (!endRead(t)) return;
    QJsonObject o = parse(r);
    if (!o.value("ok").toBool()) { setBalancesJson({}); ok(r, "balances"); return; }
    unsay(QStringLiteral("balances"));
    o.remove("ok");
    setBalancesJson(compact(o.value("ready").toBool() ? withZec(o) : o));
}

// Not on the read poll: the first read may derive an address, which waits on the sync thread.
void ZcashWalletUiBackend::loadReceive(bool periodic) {
    if (!walletOpen()) {
        setReceiveJson({}); setShieldedQrJson({}); setTransparentQrJson({});
        m_qrShieldedFor.clear(); m_qrTransparentFor.clear();
        return;
    }
    ReadTicket t;
    if (!beginRead(ReceiveRead, periodic, t)) return;
    const QString r = modules().zcash_wallet_backend.receive_info();
    if (!endRead(t)) return;
    if (!ok(r, "receive")) { setReceiveJson({}); return; }
    const QJsonObject o = parse(r);
    const QString unified = o.value("unified").toString();
    const QString transparent = o.value("transparent").toString();
    setReceiveJson(compact(QJsonObject{{"unified", unified}, {"transparent", transparent}}));
    if (unified != m_qrShieldedFor) {
        m_qrShieldedFor = unified;
        setShieldedQrJson(unified.isEmpty() ? QString() : qrModulesJson(unified));
    }
    if (transparent != m_qrTransparentFor) {
        m_qrTransparentFor = transparent;
        setTransparentQrJson(transparent.isEmpty() ? QString() : qrModulesJson(transparent));
    }
}

void ZcashWalletUiBackend::loadServers(bool periodic) {
    ReadTicket t;
    if (!beginRead(ServersRead, periodic, t)) return;
    const QString r = modules().zcash_wallet_backend.servers();
    if (!endRead(t)) return;
    setServersJson(ok(r, "servers") ? stripOk(r) : QString());
}

// tor_use, set_tor_use and the chain-source setters go by name: the backend pinned in flake.lock
// predates them. Through the bridge the generated client uses; *unknown is set by an older
// backend's unknown_method.
QString ZcashWalletUiBackend::callByName(const char *method, const QVariantList &args, bool *unknown) {
    nlohmann::json a = nlohmann::json::array();
    for (const QVariant &v : args) a.push_back(logos::qt::toWire(v));
    logos::CallError err;
    const nlohmann::json r = logos::qt::invoke(
        logos::qt::LpBridge::forTarget(modules().api, QStringLiteral("zcash_wallet_backend")), method, a, &err, Timeout().ms);
    if (unknown) *unknown = err.ok() && r.is_object() && r.value("code", std::string()) == "unknown_method";
    return err.ok() && r.is_string() ? QString::fromStdString(r.get<std::string>()) : QString();
}

// Quiet: "" on any failure, and the view then asks nothing.
void ZcashWalletUiBackend::loadTorUse(bool periodic) {
    ReadTicket t;
    if (!beginRead(TorUseRead, periodic, t)) return;
    bool unknown = false;
    const QString r = callByName("tor_use", {}, &unknown);
    if (!endRead(t)) return;
    m_torUseUnknown = unknown;
    setTorUseJson(parse(r).value("ok").toBool() ? stripOk(r) : QString());
}

// On the read poll, so quiet: the health reply describes its own failures.
void ZcashWalletUiBackend::loadServerHealth(bool periodic) {
    ReadTicket t;
    if (!beginRead(HealthRead, periodic, t)) return;
    const QString r = modules().zcash_wallet_backend.server_health();
    if (!endRead(t)) return;
    setServerHealthJson(parse(r).value("ok").toBool() ? stripOk(r) : QString());
    m_healthReadAge.restart();
}

// A module matrix, not an image: the design system has no QR control and the ui_qml sandbox
// blocks data: URIs. nayuki's qrcodegen (MIT) is vendored.
QString ZcashWalletUiBackend::qrModulesJson(const QString &text) const {
    using qrcodegen::QrCode;
    const QrCode qr = QrCode::encodeText(text.toUtf8().constData(), QrCode::Ecc::MEDIUM);
    const int n = qr.getSize();
    QString bits;
    bits.reserve(n * n);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) bits += qr.getModule(x, y) ? QLatin1Char('1') : QLatin1Char('0');
    return compact(QJsonObject{{"size", n}, {"bits", bits}});
}

// ---- history -------------------------------------------------------------------------------

void ZcashWalletUiBackend::refreshHistory() { readHistory(false); }

void ZcashWalletUiBackend::showHistoryPage(int page) {
    setHistoryPage(page < 0 ? 0 : page);
    readHistory(false);
}

// Re-read on a new scanned height (at most every 10 s while scanning), and every 15 s while a
// pending row is on screen: a send can confirm or expire without the user doing anything.
void ZcashWalletUiBackend::syncHistoryToHeight() {
    if (!walletOpen()) return;
    const QJsonValue fs = parse(syncJson()).value("fullyScanned");
    if (!fs.isDouble()) return;
    const qint64 age = m_historyReadAge.isValid() ? m_historyReadAge.elapsed() : -1;
    const bool heightDue = fs.toInteger() != m_historyHeight && (age < 0 || age >= kHistoryMinGapMs);
    const bool pendingDue = m_historyHasPending && (age < 0 || age >= kPendingHistoryPollMs);
    if (heightDue || pendingDue) readHistory(true);
}

// `quiet` is a re-read nobody asked for: it keeps the rows on screen and stays off the error line.
void ZcashWalletUiBackend::readHistory(bool quiet) {
    const auto forget = [this] {
        setHistoryJson({});
        m_historyHeight = -1;
        m_historyHasPending = false;
        m_historyReadAge.invalidate();
    };
    if (!walletOpen()) { if (!quiet) forget(); return; }
    ReadTicket t;
    if (!beginRead(HistoryRead, quiet, t)) return;
    const QString r = modules().zcash_wallet_backend.history(historyPage());
    if (!endRead(t)) return;
    QJsonObject o = parse(r);
    if (!(quiet ? o.value("ok").toBool() : ok(r, "history"))) { if (!quiet) forget(); return; }
    o.remove("ok");
    o = historyWithZec(o);
    setHistoryJson(compact(o));
    m_historyHasPending = false;
    for (const QJsonValue &row : o.value("rows").toArray())
        if (row.toObject().value("pending").toBool()) { m_historyHasPending = true; break; }
    m_historyReadAge.restart();
    // Watermarked only on success, so a failed read is tried again on the next tick.
    const QJsonValue fs = parse(syncJson()).value("fullyScanned");
    m_historyHeight = fs.isDouble() ? fs.toInteger() : -1;
}

// ---- wallet jobs ---------------------------------------------------------------------------

void ZcashWalletUiBackend::setActiveNetwork(QString network) {
    if (closing("a network switch")) return;
    setLastError({});
    if (!ok(modules().zcash_wallet_backend.set_active_network(network), "network")) return;
    // Nothing read for the network before applies now.
    ++m_readGen;
    refresh();
}

// A lifecycle call answers a job id and settles later. One at a time: a second would orphan the first.
void ZcashWalletUiBackend::track(const QString &reply, const QString &kind, const QString &name) {
    if (!ok(reply, kind)) return;
    const QString id = parse(reply).value("jobId").toString();
    if (id.isEmpty()) { say(kind + ": no job id returned"); return; }
    m_pendingName = name;
    setPendingJobKind(kind);
    setPendingJobId(id);
    setBusy(true);
    if (!m_unloading) m_jobPoll.start(kJobPollMs);
}

void ZcashWalletUiBackend::pollJob() {
    const QString id = pendingJobId();
    if (id.isEmpty()) { m_jobPoll.stop(); setBusy(false); return; }
    // One read at a time: the timer and job_finished would start another while this one is out.
    if (m_jobReading || m_unloading) return;
    m_jobReading = true;
    const QString r = modules().zcash_wallet_backend.job_status(id);
    m_jobReading = false;
    // Settled meanwhile, by a read started while this one was out.
    if (pendingJobId() != id) return;
    // The app began closing while the read was out: its unlocks are answered, and nothing more starts.
    if (closing("following the wallet job")) return;
    if (r.isEmpty()) return;  // the call itself failed; ask again on the next tick
    const QJsonObject st = parse(r);
    // A job the backend does not know (it restarted) will never settle.
    const QString state = st.value("ok").toBool() ? st.value("state").toString() : QStringLiteral("failed");
    if (state != "done" && state != "failed" && state != "cancelled") return;
    m_jobPoll.stop();
    const QString kind = pendingJobKind();
    const QString error = st.value("error").toString();
    const QString name = st.value("result").toObject().value("name").toString();
    const QJsonObject last{{"jobId", id}, {"kind", kind}, {"state", state}, {"error", error},
                           {"name", name.isEmpty() ? m_pendingName : name}};
    if (state != "done") say(kind + ": " + (error.isEmpty() ? state : error));
    // The unlock requests waiting on this open hear how it went.
    answerUnlocks(m_unlocks.jobSettled(id.toStdString(), state == "done" && kind == "open",
                                       last.value("name").toString().toStdString(), state.toStdString()));
    m_pendingName.clear();
    setPendingJobId({});
    setPendingJobKind({});
    setBusy(false);
    // Status first: the view reads the settled job against it.
    refresh();
    setLastJobJson(compact(last));
}

void ZcashWalletUiBackend::openWallet(QString name, QString password) {
    if (closing("open")) return;
    setLastError({});
    if (busy()) {
        say("open: another wallet job is still running");
        answerUnlocks(m_unlocks.openSent(name.toStdString(), {}, "another wallet job is still running"));
        return;
    }
    track(modules().zcash_wallet_backend.open_wallet(name, password), "open", name);
    // The open sent for the wallet another app asked to unlock answers it once it settles.
    answerUnlocks(m_unlocks.openSent(name.toStdString(), busy() ? pendingJobId().toStdString() : std::string(),
                                     "the open was refused"));
}

void ZcashWalletUiBackend::createWallet(QString name, QString password) {
    if (closing("create")) return;
    setLastError({});
    if (busy()) { say("create: another wallet job is still running"); return; }
    track(modules().zcash_wallet_backend.create_wallet(name, password), "create", name);
}

void ZcashWalletUiBackend::restoreWallet(QString name, QString password, QString phrase, int birthdayHeight) {
    if (closing("restore")) return;
    setLastError({});
    if (busy()) { say("restore: another wallet job is still running"); return; }
    const QJsonObject p{{"name", name}, {"password", password}, {"phrase", phrase},
                        {"birthdayHeight", birthdayHeight}};
    track(modules().zcash_wallet_backend.restore_wallet(compact(p)), "restore", name);
}

void ZcashWalletUiBackend::changePassword(QString oldPassword, QString newPassword) {
    if (closing("change password")) return;
    setLastError({});
    if (busy()) { say("change password: another wallet job is still running"); return; }
    track(modules().zcash_wallet_backend.change_password(oldPassword, newPassword), "change password",
          parse(statusJson()).value("name").toString());
}

void ZcashWalletUiBackend::closeWallet() {
    if (closing("close")) return;
    setLastError({});
    if (busy()) { say("close: another wallet job is still running"); return; }
    track(modules().zcash_wallet_backend.close_wallet(), "close", parse(statusJson()).value("name").toString());
}

// Returned, not published: the view shows it once and drops it.
QString ZcashWalletUiBackend::revealSeed(QString password) {
    if (closing("reveal recovery phrase")) return {};
    setLastError({});
    const QString r = modules().zcash_wallet_backend.reveal_seed(password);
    return ok(r, "recovery phrase") ? parse(r).value("phrase").toString() : QString();
}

QString ZcashWalletUiBackend::exportViewingKey(QString password) {
    if (closing("export viewing key")) return {};
    setLastError({});
    const QString r = modules().zcash_wallet_backend.export_viewing_key(password);
    return ok(r, "viewing key") ? parse(r).value("ufvk").toString() : QString();
}

// ---- spending ------------------------------------------------------------------------------

// A settled send still on screen gives way to a new one; a live one does not.
bool ZcashWalletUiBackend::clearSettledSend() {
    if (sendRequestId().isEmpty()) return true;
    if (liveSend(parse(sendStatusJson()).value("state").toString())) {
        setSendError(QStringLiteral("A send is already open: approve or cancel it first."));
        return false;
    }
    dismissSend();
    return true;
}

void ZcashWalletUiBackend::prepareSend(QString recipient, QString amountZec, QString memo, bool allowMixedPools) {
    if (closing("prepare send")) return;
    setSendError({});
    if (!clearSettledSend()) return;
    const QString to = recipient.trimmed();
    QJsonObject request;
    if (to.startsWith(QLatin1String("zcash:"), Qt::CaseInsensitive)) {
        request.insert("uri", to);
    } else {
        bool valid = false;
        const qint64 amount = parseZec(amountZec, &valid);
        if (!valid) { setSendError(QStringLiteral("Enter an amount in ZEC, with at most 8 decimals.")); return; }
        QJsonObject r{{"address", to}, {"amount", amount}};
        if (!memo.isEmpty()) r.insert("memo", memo);
        request.insert("recipients", QJsonArray{r});
    }
    if (allowMixedPools) request.insert("allowMixedPools", true);
    startSend(modules().zcash_wallet_backend.prepare_send(compact(request)));
}

void ZcashWalletUiBackend::shieldAddress(QString address) {
    if (closing("shield")) return;
    setSendError({});
    if (!clearSettledSend()) return;
    startSend(modules().zcash_wallet_backend.prepare_shielding(address));
}

void ZcashWalletUiBackend::startSend(const QString &reply) {
    const QJsonObject o = parse(reply);
    const QString id = o.value("requestId").toString();
    if (!o.value("ok").toBool() || id.isEmpty()) {
        setSendError(o.value("error").toString(QStringLiteral("the wallet backend did not answer")));
        return;
    }
    adoptSend(id);
}

void ZcashWalletUiBackend::adoptSend(const QString &id) {
    if (closing("following a send")) return;
    m_sendPoll.stop();
    setSendError({});
    setSendRequestId(id);
    setSendStatusJson(QStringLiteral("{\"state\":\"preparing\"}"));
    m_sendPoll.start(kSendPollMs);
    pollSend();
}

// After a view reload, pick the open send back up rather than leave it to expire unseen.
void ZcashWalletUiBackend::recoverSend() {
    if (!sendRequestId().isEmpty() || m_unloading) return;
    const QJsonObject o = parse(modules().zcash_wallet_backend.list_sends());
    for (const QJsonValue &v : o.value("sends").toArray()) {
        const QJsonObject s = v.toObject();
        if (liveSend(s.value("state").toString())) { adoptSend(s.value("requestId").toString()); return; }
    }
}

void ZcashWalletUiBackend::pollSend() {
    const QString id = sendRequestId();
    if (id.isEmpty()) { m_sendPoll.stop(); return; }
    if (m_sendReading || m_unloading) return;
    m_sendReading = true;
    const QString r = modules().zcash_wallet_backend.send_status(id);
    m_sendReading = false;
    // Dismissed, cancelled or replaced while the read was out: it describes a send gone from screen.
    if (sendRequestId() != id || closing("following a send")) return;
    if (r.isEmpty()) return;  // the call itself failed; ask again on the next tick
    QJsonObject o = parse(r);
    if (!o.value("ok").toBool()) {
        // The backend lost the send. Past signing, nobody can say whether it went out.
        m_sendPoll.stop();
        const bool signing = parse(sendStatusJson()).value("state").toString() == "signing";
        const QString error = o.value("error").toString(QStringLiteral("the wallet backend did not answer"));
        setSendStatusJson(compact(QJsonObject{{"state", signing ? "unknown" : "failed"}, {"error", error}}));
        setSendError(error);
        return;
    }
    o.remove("ok");
    setSendStatusJson(compact(sendWithZec(o)));
    const QString state = o.value("state").toString();
    const QString error = o.value("error").toString();
    // needs_mixed_pools is a question for the user, not an error: the view asks it.
    if (!liveSend(state) && state != "sent" && state != "cancelled" && !error.startsWith(QLatin1String("needs_mixed_pools:")))
        setSendError(error);
    if (!liveSend(state)) {
        m_sendPoll.stop();
        // An unknown outcome may have moved money too: Activity is where the answer shows.
        if (state == "sent" || state == "unknown") { loadBalances(); readHistory(true); }
    }
}

void ZcashWalletUiBackend::approveSend(QString password) {
    if (closing("approve send")) return;
    setSendError({});
    const QString id = sendRequestId();
    if (id.isEmpty()) return;
    const QJsonObject o = parse(modules().zcash_wallet_backend.approve_send(id, password));
    if (sendRequestId() != id) return;  // off the screen meanwhile
    if (!o.value("ok").toBool())
        setSendError(o.value("error").toString(QStringLiteral("the wallet backend did not answer")));
    if (closing("following the approved send")) return;
    m_sendPoll.start(kSendPollMs);
    pollSend();
}

void ZcashWalletUiBackend::cancelSend() {
    if (closing("cancel send")) return;
    const QString id = sendRequestId();
    if (id.isEmpty()) return;
    const QJsonObject o = parse(modules().zcash_wallet_backend.cancel_send(id));
    if (sendRequestId() != id) return;  // off the screen meanwhile
    if (!o.value("ok").toBool()) {
        // Refused once signing began: keep the send on screen rather than claim it was cancelled.
        setSendError(o.value("error").toString(QStringLiteral("the wallet backend did not answer")));
        pollSend();
        return;
    }
    dismissSend();
}

// Local only: the backend keeps its record either way.
void ZcashWalletUiBackend::dismissSend() {
    m_sendPoll.stop();
    setSendRequestId({});
    setSendStatusJson(QStringLiteral("{}"));
    setSendError({});
}

// ---- the ZIP 318 migration -----------------------------------------------------------------

bool ZcashWalletUiBackend::migrationLive() const {
    const QString s = parse(migrationJson()).value("status").toString();
    return s == "planning" || s == "committed" || s == "in_progress";
}

// Asynchronous: migration_status() waits on the wallet thread, which may be scanning or proving.
void ZcashWalletUiBackend::loadMigration() {
    if (m_unloading) return;
    if (!walletOpen()) { setMigrationJson({}); return; }
    // One read at a time; a callback lost for 30 s no longer blocks the next.
    if (m_migrationReading && m_migrationReadAge.isValid() && m_migrationReadAge.elapsed() < kMigrationPollMs) return;
    m_migrationReading = true;
    m_migrationReadAge.restart();
    const QString wallet = parse(statusJson()).value("name").toString();
    modules().zcash_wallet_backend.migration_statusAsync([this, wallet](QString r) {
        QTimer::singleShot(0, this, [this, wallet, r] {
            m_migrationReading = false;
            const QJsonObject o = parse(r);
            // A busy wallet keeps the last answer on screen; another wallet's answer is dropped.
            if (o.value("ok").toBool() && walletOpen() && parse(statusJson()).value("name").toString() == wallet)
                setMigrationJson(compact(migrationWithZec(o)));
        });
    });
}

// The payload is migration_status()'s shape, or only { needsApproval }: merged over the last
// read. paused and needsApproval come only with a full read, so one follows.
void ZcashWalletUiBackend::applyMigrationEvent(const QString &payload) {
    const QJsonObject ev = parse(payload);
    if (ev.isEmpty() || !walletOpen()) return;
    QJsonObject cur = parse(migrationJson());
    for (auto it = ev.constBegin(); it != ev.constEnd(); ++it) cur.insert(it.key(), it.value());
    setMigrationJson(compact(migrationWithZec(cur)));
    if (ev.contains("status")) loadMigration();
}

void ZcashWalletUiBackend::startMigrationStep(const QString &kind, const std::function<QString()> &call) {
    m_migrationStarting = true;
    setMigrationJobKind(kind);
    const QString reply = call();
    m_migrationStarting = false;
    trackMigration(reply, kind);
}

void ZcashWalletUiBackend::trackMigration(const QString &reply, const QString &kind) {
    const QJsonObject o = parse(reply);
    const QString id = o.value("jobId").toString();
    if (!o.value("ok").toBool() || id.isEmpty()) {
        setMigrationJobKind({});
        setMigrationError(o.value("error").toString(QStringLiteral("the wallet backend did not answer")));
        return;
    }
    m_migrationJobId = id;
    setMigrationJobKind(kind);
    if (!m_unloading) m_migrationJobPoll.start(kJobPollMs);
}

void ZcashWalletUiBackend::pollMigrationJob() {
    if (m_migrationJobId.isEmpty()) {
        m_migrationJobPoll.stop();
        if (!m_migrationStarting) setMigrationJobKind({});
        return;
    }
    if (m_migrationJobReading || m_unloading) return;
    const QString id = m_migrationJobId;
    m_migrationJobReading = true;
    const QString r = modules().zcash_wallet_backend.job_status(id);
    m_migrationJobReading = false;
    if (m_migrationJobId != id || closing("following the migration step")) return;  // settled meanwhile
    if (r.isEmpty()) return;  // the call itself failed; ask again on the next tick
    const QJsonObject st = parse(r);
    const QString state = st.value("ok").toBool() ? st.value("state").toString() : QStringLiteral("failed");
    if (state != "done" && state != "failed" && state != "cancelled") return;
    m_migrationJobPoll.stop();
    const QString kind = migrationJobKind();
    m_migrationJobId.clear();
    setMigrationJobKind({});
    if (state != "done") {
        const QString error = st.value("error").toString(state);
        setMigrationError(error);
        if (kind == "approve" && planConsumed(error)) dropPlan();
    } else if (kind == "plan") {
        const QJsonObject result = st.value("result").toObject();
        const QJsonObject preview = result.value("preview").toObject();
        m_planId = result.value("planId").toString();
        m_planDigest = preview.value("digest").toString();
        setMigrationPlanJson(compact(planWithZec(preview)));
    } else if (kind == "approve") {
        dropPlan();
    }
    loadMigration();
    loadBalances();
}

void ZcashWalletUiBackend::dropPlan() {
    m_planId.clear();
    m_planDigest.clear();
    setMigrationPlanJson({});
}

// The core runs one migration step at a time; a second would race the first.
bool ZcashWalletUiBackend::migrationIdle() {
    setMigrationError({});
    if (m_migrationJobId.isEmpty() && !m_migrationStarting) return true;
    setMigrationError(QStringLiteral("A migration step is still running."));
    return false;
}

void ZcashWalletUiBackend::planMigration() {
    if (closing("plan migration")) return;
    if (!migrationIdle()) return;
    dropPlan();
    startMigrationStep("plan", [this] { return modules().zcash_wallet_backend.prepare_migration("private"); });
}

void ZcashWalletUiBackend::migrateNow() {
    if (closing("migrate now")) return;
    setSendError({});
    if (!clearSettledSend()) return;
    startSend(modules().zcash_wallet_backend.prepare_migration("now"));
}

void ZcashWalletUiBackend::approveMigration(QString password) {
    if (closing("approve migration")) return;
    if (!migrationIdle()) return;
    if (m_planId.isEmpty()) { setMigrationError(QStringLiteral("There is no plan to approve: plan the migration again.")); return; }
    startMigrationStep("approve", [&] {
        return modules().zcash_wallet_backend.approve_migration(m_planId, m_planDigest, password);
    });
}

void ZcashWalletUiBackend::pauseMigration() {
    if (closing("pause migration")) return;
    if (migrationIdle()) startMigrationStep("pause", [this] { return modules().zcash_wallet_backend.pause_migration(); });
}

void ZcashWalletUiBackend::resumeMigration() {
    if (closing("resume migration")) return;
    if (migrationIdle()) startMigrationStep("resume", [this] { return modules().zcash_wallet_backend.resume_migration(); });
}

void ZcashWalletUiBackend::cancelMigration() {
    if (closing("cancel migration")) return;
    if (migrationIdle()) startMigrationStep("cancel", [this] { return modules().zcash_wallet_backend.cancel_migration(); });
}

bool ZcashWalletUiBackend::dismissMigrationPlan() {
    // Approving signs the run's transactions, which go out on schedule: the plan stays until the
    // approval settles, its first call included. The view's Cancel is off meanwhile, but its copy
    // of the job lags.
    if (migrationJobKind() == QLatin1String("approve")) {
        qInfo() << "zcash_wallet_ui: the migration plan stays while its approval signs";
        return false;
    }
    dropPlan();
    setMigrationError({});
    return true;
}

// ---- receiving and network -----------------------------------------------------------------

// { ok, valid, kind, shielded, receivers? } or { ok, valid: false, reason } on the active network.
QString ZcashWalletUiBackend::addressValid(QString text) {
    if (closing("address check")) return {};
    return modules().zcash_wallet_backend.address_valid(text.trimmed());
}

void ZcashWalletUiBackend::newAddress() {
    if (closing("new address")) return;
    setLastError({});
    if (ok(modules().zcash_wallet_backend.new_address(), "new address")) loadReceive();
}

// ---- servers and privacy: each returns "" or the refusal --------------------------------------

namespace {
const QString kLocked = QStringLiteral("Close the wallet to change these settings.");
const QString kClosing = QStringLiteral("The app is closing.");
const QString kChanged = QStringLiteral("The settings changed meanwhile: look them over and try again.");
}

// Reloads what the change touched and returns the refusal, if any.
QString ZcashWalletUiBackend::settingsChange(const QString &reply) {
    const QJsonObject o = parse(reply);
    // Nothing read before the change applies now.
    if (o.value("ok").toBool()) ++m_readGen;
    loadServers();
    loadServerHealth();
    return o.value("ok").toBool() ? QString() : o.value("error").toString(QStringLiteral("the wallet backend did not answer"));
}

// Also answers the first-run choice. The node refuses it while any wallet is open.
QString ZcashWalletUiBackend::setTorUse(QString mode) {
    if (closing("Tor use")) return kClosing;
    if (walletOpen()) return kLocked;
    const QString r = callByName("set_tor_use", {mode});
    if (parse(r).value("ok").toBool()) ++m_readGen;
    loadTorUse();
    return settingsChange(r);
}

// "direct" is no proxy, for regtest: elsewhere going without Tor is torUse none.
QString ZcashWalletUiBackend::setProxy(QString proxy) {
    if (closing("proxy")) return kClosing;
    if (walletOpen()) return kLocked;
    proxy = proxy.trimmed();
    const QJsonObject cfg{{"proxy", proxy}, {"proxyRequired", proxy != QLatin1String("direct")}};
    return settingsChange(modules().zcash_wallet_backend.set_proxy(compact(cfg)));
}

// The list as set_servers takes it, `edit` applied; the node module validates the result.
QString ZcashWalletUiBackend::editServers(const std::function<QString(QJsonArray &)> &edit) {
    if (closing("servers")) return kClosing;
    if (walletOpen()) return kLocked;
    const quint64 gen = m_readGen;
    const QJsonObject current = parse(modules().zcash_wallet_backend.servers());
    // The read nests. set_servers writes to the network active when it lands, so a switch, another
    // save, an open or the close meanwhile would write this list where it doesn't belong.
    if (closing("servers")) return kClosing;
    if (walletOpen()) return kLocked;
    if (m_readGen != gen) return kChanged;
    if (!current.value("ok").toBool()) return current.value("error").toString(QStringLiteral("the wallet backend did not answer"));
    QJsonArray list;
    for (const QJsonValue &v : current.value("servers").toArray()) {
        const QJsonObject s = v.toObject();
        QJsonObject in;
        for (const char *key : {"id", "url", "operator", "label", "enabled", "classes", "direct"}) in.insert(QLatin1String(key), s.value(QLatin1String(key)));
        list.append(in);
    }
    if (const QString refused = edit(list); !refused.isEmpty()) return refused;
    return settingsChange(modules().zcash_wallet_backend.set_servers(compact(list)));
}

QString ZcashWalletUiBackend::addServer(QString address, QString name) {
    address = address.trimmed();
    name = name.trimmed();
    // The host only names the entry: the node module parses and normalizes the URL itself.
    const QString host = QUrl(address.contains(QLatin1String("://")) ? address : QStringLiteral("http://") + address).host();
    if (host.isEmpty()) return QStringLiteral("Enter a server address, such as 192.168.1.20 or https://host:443.");
    if (name.size() > 64) return QStringLiteral("A name is at most 64 characters.");
    return editServers([&](QJsonArray &list) {
        QString base = host;
        base.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._-]")), QStringLiteral("-"));
        base.truncate(56);
        auto taken = [&](const QString &id) {
            for (const QJsonValue &v : list)
                if (v.toObject().value("id").toString() == id) return true;
            return false;
        };
        QString id = base;
        for (int n = 2; taken(id); ++n) id = base + QLatin1Char('-') + QString::number(n);
        const QString op = (name.isEmpty() ? host : name).left(64);
        list.append(QJsonObject{{"id", id}, {"url", address}, {"operator", op}, {"label", name}, {"enabled", true}});
        return QString();
    });
}

QString ZcashWalletUiBackend::removeServer(QString id) {
    return editServers([&](QJsonArray &list) {
        for (qsizetype i = 0; i < list.size(); ++i) {
            if (list[i].toObject().value("id").toString() != id) continue;
            list.removeAt(i);
            return QString();
        }
        return QStringLiteral("%1 is not in the list.").arg(id);
    });
}

QString ZcashWalletUiBackend::setServerEnabled(QString id, bool enabled) {
    return editServers([&](QJsonArray &list) {
        for (qsizetype i = 0; i < list.size(); ++i) {
            QJsonObject s = list[i].toObject();
            if (s.value("id").toString() != id) continue;
            s.insert("enabled", enabled);
            list[i] = s;
            return QString();
        }
        return QStringLiteral("%1 is not in the list.").arg(id);
    });
}

QString ZcashWalletUiBackend::setServerTor(QString id, bool tor) {
    return editServers([&](QJsonArray &list) {
        for (qsizetype i = 0; i < list.size(); ++i) {
            QJsonObject s = list[i].toObject();
            if (s.value("id").toString() != id) continue;
            s.insert("direct", !tor);
            list[i] = s;
            return QString();
        }
        return QStringLiteral("%1 is not in the list.").arg(id);
    });
}

// The backend only notes it, so the answer is not awaited.
void ZcashWalletUiBackend::watchServers(bool on) {
    if (m_unloading) return;
    modules().zcash_wallet_backend.watch_serversAsync(on, [](QString) {});
}

// ---- the local node ------------------------------------------------------------------------

QString ZcashWalletUiBackend::setLocalNode(bool enabled) {
    if (closing("local node")) return kClosing;
    if (walletOpen()) return kLocked;
    const QJsonObject o = parse(modules().zcash_wallet_backend.set_local_node(enabled));
    if (o.value("ok").toBool()) ++m_readGen;
    loadServers();
    refreshLocalNode();
    return o.value("ok").toBool() ? QString() : o.value("error").toString(QStringLiteral("the wallet backend did not answer"));
}

QString ZcashWalletUiBackend::setLocalNodeModule(QString module) {
    return settingsByName("set_local_node_module", {module});
}

QString ZcashWalletUiBackend::setPrunedFallback(bool on) {
    return settingsByName("set_pruned_fallback", {on});
}

// A settings change the pinned backend may predate: an older one says so instead of failing quietly.
QString ZcashWalletUiBackend::settingsByName(const char *method, const QVariantList &args) {
    if (closing(method)) return kClosing;
    if (walletOpen()) return kLocked;
    bool unknown = false;
    const QString r = callByName(method, args, &unknown);
    if (unknown) return QStringLiteral("The wallet backend is too old for this setting.");
    const QString refused = settingsChange(r);
    refreshLocalNode();
    return refused;
}

QString ZcashWalletUiBackend::setChainSource(QString source) {
    return settingsByName("set_chain_source", {source});
}

QString ZcashWalletUiBackend::setOwnServer(QString address, bool tor) {
    return settingsByName("set_own_server", {compact(QJsonObject{{"url", address.trimmed()}, {"tor", tor}})});
}

QString ZcashWalletUiBackend::setLocalSends(QString via) {
    return settingsByName("set_local_sends", {via});
}

QString ZcashWalletUiBackend::applyPreset(QString name) {
    return settingsByName("apply_preset", {name});
}

// Asynchronous: with zebrad_module absent the node module waits 1.5 s for it.
void ZcashWalletUiBackend::refreshLocalNode() {
    if (m_unloading) return;
    if (m_localNodeReading && m_localNodeReadAge.isValid() && m_localNodeReadAge.elapsed() < kLocalNodeReadMs) return;
    m_localNodeReading = true;
    m_localNodeReadAge.restart();
    // Stamped with the network asked about, so the view drops an answer for another one.
    const QString network = parse(networksJson()).value("active").toString();
    modules().zcash_wallet_backend.local_nodeAsync([this, network](QString r) {
        QTimer::singleShot(0, this, [this, network, r] {
            m_localNodeReading = false;
            QJsonObject o = parse(r);
            if (!o.value("ok").toBool())
                o = QJsonObject{{"available", false},
                                {"error", o.value("error").toString(QStringLiteral("the wallet backend did not answer"))}};
            o.remove("ok");
            o.insert("network", network);
            setLocalNodeJson(compact(o));
        });
    });
}

// ---- intents delivered through intents_module ------------------------------------------------
// The only path: the view no longer answers on Basecamp's QML intent path.

QString ZcashWalletUiBackend::deliver(const QString &dispatch, const QString &intent,
                                      const QString &paramsJson, const QString &requester) {
    const bool manage = intent == QLatin1String("zcash.accounts.manage");
    if (!manage && intent != QLatin1String("zcash.wallet.unlock")) return QStringLiteral("{\"ok\":false}");
    // The close is done (unloadFinished(), or Synchronous): the host may tear the backend down
    // before an answer goes out, so it is refused instead of taken.
    if (m_unloadDone) {
        qInfo().noquote() << "zcash_wallet_ui: refused" << intent << "for" << requester << "as the app has closed";
        return QStringLiteral("{\"ok\":false}");
    }
    // Held from here until its answer settles: the close waits for it.
    hold();
    if (m_unloading) {
        // Answered cancelled. Refused instead, intents_module wouldn't end the request, and its
        // asker would wait for the broker's deadline.
        qInfo().noquote() << "zcash_wallet_ui:" << intent << "for" << requester << "answered cancelled: the app is closing";
        QTimer::singleShot(0, this, [this, dispatch] { respondIntent(dispatch, false, QStringLiteral("cancelled")); });
        return QStringLiteral("{\"ok\":true}");
    }
    // Taken at once and handled after this call returns, unless the app closes first.
    m_arriving.insert(dispatch);
    if (manage) {
        // A hand-off: arriving is the request, and Basecamp has brought the app forward.
        qInfo().noquote() << "zcash_wallet_ui: zcash.accounts.manage for" << requester;
        QTimer::singleShot(0, this, [this, dispatch] {
            if (!m_arriving.remove(dispatch)) return;
            respondIntent(dispatch, true, {});
            emit accountsManageRequested();
        });
        return QStringLiteral("{\"ok\":true}");
    }
    const QString wallet = parse(paramsJson).value("wallet").toString();
    const quint64 epoch = m_intentsEpoch;
    QTimer::singleShot(0, this, [this, dispatch, wallet, requester, epoch] {
        if (m_arriving.remove(dispatch)) takeUnlock(dispatch, wallet, requester, epoch);
    });
    return QStringLiteral("{\"ok\":true}");
}

// A wallet already open answers at once; otherwise the request waits for the person.
void ZcashWalletUiBackend::takeUnlock(const QString &dispatch, const QString &wallet, const QString &requester,
                                      quint64 epoch) {
    // intents_module started over or went away since: nobody waits for the answer, and
    // intentsRestarted(), run inside the status read, missed this one.
    const auto gone = [&] {
        if (epoch == m_intentsEpoch) return false;
        qInfo().noquote() << "zcash_wallet_ui: zcash.wallet.unlock for" << requester << "dropped: intents_module started over";
        release();
        return true;
    };
    if (gone()) return;
    if (wallet.isEmpty()) {
        qInfo().noquote() << "zcash_wallet_ui: zcash.wallet.unlock for" << requester << "names no wallet";
        respondIntent(dispatch, false, QStringLiteral("bad_request"));
        return;
    }
    const quint64 walletGen = m_walletGen;
    loadStatus();
    // Another wallet, or none, and the event was missed: its reads were cleared, so read them.
    if (m_walletGen != walletGen) QTimer::singleShot(0, this, [this] { refresh(); });
    if (gone()) return;
    // The app began closing while the status was read: the close answered what it held, not this.
    if (m_unloading) {
        qInfo().noquote() << "zcash_wallet_ui: zcash.wallet.unlock for" << requester << "answered cancelled: the app is closing";
        respondIntent(dispatch, false, QStringLiteral("cancelled"));
        return;
    }
    const QString open = walletOpen() ? parse(statusJson()).value("name").toString() : QString();
    // An open running now for the same wallet answers this request too.
    const bool opening = busy() && pendingJobKind() == QLatin1String("open");
    answerUnlocks(m_unlocks.take(dispatch.toStdString(), wallet.toStdString(), open.toStdString(),
                                 opening ? pendingJobId().toStdString() : std::string(),
                                 opening ? m_pendingName.toStdString() : std::string(),
                                 unlockNow()));
    if (m_unlocks.shownDispatch() == dispatch.toStdString()) {
        qInfo().noquote() << "zcash_wallet_ui: zcash.wallet.unlock for" << requester << "is on screen";
        emit unlockRequested(wallet, dispatch);
    } else if (opening && m_pendingName == wallet) {
        qInfo().noquote() << "zcash_wallet_ui: zcash.wallet.unlock for" << requester << "waits on the open in flight";
    }
}

// The open sheet closed with no open sent for the wallet asked for.
void ZcashWalletUiBackend::dismissUnlock(QString request) {
    answerUnlocks(m_unlocks.dismiss(request.toStdString()));
}

// Sends each answer, then shows what waits on screen, and when intents_module gives up on it.
void ZcashWalletUiBackend::answerUnlocks(const UnlockBook::Answers &answers) {
    for (const auto &a : answers) {
        qInfo().noquote() << "zcash_wallet_ui: zcash.wallet.unlock answered"
                          << (a.ok ? QStringLiteral("ok") : QString::fromStdString(a.error))
                          << "(" + QString::fromStdString(a.why) + ")";
        respondIntent(QString::fromStdString(a.dispatch), a.ok, QString::fromStdString(a.error));
    }
    setUnlockWallet(QString::fromStdString(m_unlocks.shownWallet()));
    setUnlockRequest(QString::fromStdString(m_unlocks.shownDispatch()));
    const qint64 due = m_unlocks.shownDeadline();
    if (due == 0) { m_unlockExpiry.stop(); return; }
    m_unlockExpiry.start(int(qMax<qint64>(0, due - unlockNow())));
}

// A clock that only goes forward: the deadline is not moved by changes to the system time.
qint64 ZcashWalletUiBackend::unlockNow() {
    if (!m_unlockClock.isValid()) m_unlockClock.start();
    return m_unlockClock.elapsed();
}

void ZcashWalletUiBackend::respondIntent(const QString &dispatch, bool ok, const QString &error) {
    sendIntentAnswer(dispatch, ok, ok ? QString() : error, 1, false);
}

// Each try is short once the app closes, and the one after a failure then goes at once, as the
// last, if it can settle before the close's deadline: the close waits for it, and the host only a
// little while for the close.
void ZcashWalletUiBackend::sendIntentAnswer(const QString &dispatch, bool ok, const QString &error, int attempt, bool last) {
    if (dispatch.isEmpty() || !isContextReady()) {
        qWarning().noquote() << "zcash_wallet_ui: no intents_module to answer" << dispatch;
        release();
        return;
    }
    modules().bind_intents(kIntentsModule).respondAsyncResult(dispatch, ok, QStringLiteral("{}"), error,
        [this, dispatch, ok, error, attempt, last](logos::AsyncResult<QString> res) {
            QTimer::singleShot(0, this, [this, dispatch, ok, error, attempt, last, res] {
                // A reply either way is final. Refused means intents_module no longer waits for this
                // answer (answered already, withdrawn by its asker, or past its deadline).
                if (res.ok() && !res.value.isEmpty()) {
                    if (!parse(res.value).value("ok").toBool())
                        qInfo().noquote() << "zcash_wallet_ui: intents_module did not take the answer to" << dispatch;
                    release();
                    return;
                }
                // No reply: the answer may not have arrived. Sending it again is safe, because a
                // second copy of one that did arrive is refused.
                const bool noTime = m_unloading && m_unloadClock.elapsed() + kUnloadCallMs > kUnloadBudgetMs;
                if (last || attempt >= kAnswerAttempts || noTime) {
                    qWarning().noquote() << "zcash_wallet_ui: could not answer" << dispatch << "after" << attempt << "tries";
                    release();
                    return;
                }
                if (m_unloading) {
                    sendIntentAnswer(dispatch, ok, error, attempt + 1, true);
                    return;
                }
                // Kept until then, so a close in the meantime sends it at once.
                m_answersDue.insert(dispatch, {ok, error, attempt});
                QTimer::singleShot(kAnswerRetryMs * attempt, this, [this, dispatch] {
                    if (!m_answersDue.contains(dispatch)) return;
                    const DueAnswer due = m_answersDue.take(dispatch);
                    sendIntentAnswer(dispatch, due.ok, due.error, due.attempt + 1, false);
                });
            });
        },
        Timeout(m_unloading ? kUnloadCallMs : kIntentsCallMs));
}

void ZcashWalletUiBackend::intentsRestarted(bool gone) {
    if (m_unloading) return;
    qInfo() << "zcash_wallet_ui: intents_module started over; its requests are gone";
    // Delivered: no asker is left to answer, so the unlock on screen comes down unanswered.
    const std::size_t dropped = m_unlocks.forget();
    answerUnlocks({});
    for (std::size_t i = 0; i < dropped; ++i) release();
    // Asked: none of it settles now. Gone for good, nor does an ask whose request() reply is still
    // to come: that reply counts as a replaced ask's. Started over, that ask may have gone to the
    // new one, and a reply from the old one ends it as failed anyway.
    for (const QString &intent : m_asks.keys()) {
        Ask &ask = m_asks[intent];
        if (!ask.handle.isEmpty()) finishAsk(intent, QStringLiteral("failed"));
        else if (gone && ask.asking.waiting(ask.number)) {
            ++ask.number;
            finishAsk(intent, QStringLiteral("failed"));
        }
    }
}

// Every delivery taken is answered, or waits for an answer already sent; each answer's last try
// is short. Done once all of them, and the withdrawals, have settled: answers in flight, retries
// and deliveries taken during the close included. Or at kUnloadBudgetMs, inside the host's grace.
LogosShutdown ZcashWalletUiBackend::aboutToUnload() {
    m_unloading = true;
    m_unloadClock.start();
    // Held until this returns, so no reply can finish the close before then.
    hold();
    // Nothing new starts: no poll, no read, no slot's call (closing()).
    m_readPoll.stop();
    m_jobPoll.stop();
    m_sendPoll.stop();
    m_migrationJobPoll.stop();
    m_unlockExpiry.stop();
    // Taken, not handled yet: nothing here will handle them now.
    for (const QString &dispatch : std::exchange(m_arriving, QSet<QString>()))
        respondIntent(dispatch, false, QStringLiteral("cancelled"));
    // Waiting to be sent again: a last try now.
    const QHash<QString, DueAnswer> due = std::exchange(m_answersDue, {});
    for (auto it = due.cbegin(); it != due.cend(); ++it)
        sendIntentAnswer(it.key(), it->ok, it->error, it->attempt + 1, true);
    for (const UnlockBook::Answer &a : m_unlocks.closeAll("the app closed"))
        respondIntent(QString::fromStdString(a.dispatch), false, QStringLiteral("cancelled"));
    for (auto it = m_asks.begin(); it != m_asks.end(); ++it) {
        // A reply still to come, replaced or not, is waited for and withdraws what intents_module
        // took (asked()); an open request is withdrawn now.
        m_held += it->asking.close();
        withdrawOnUnload(it->handle, it->receipt);
        ++it->number;
        it->handle.clear();
        it->receipt.clear();
    }
    release();
    if (m_unloadDone) return LogosShutdown::Synchronous;
    QTimer::singleShot(kUnloadBudgetMs, Qt::PreciseTimer, this, [this] { unloadDeadline(); });
    return LogosShutdown::Asynchronous;
}

void ZcashWalletUiBackend::unloadDeadline() {
    if (m_unloadDone) return;
    qWarning().noquote() << "zcash_wallet_ui: the close is done with" << m_held << "answers or withdrawals still out";
    m_held = 0;
    m_unloadDone = true;
    unloadFinished();
}

bool ZcashWalletUiBackend::closing(const char *what) const {
    if (!m_unloading) return false;
    qInfo().noquote() << "zcash_wallet_ui:" << what << "not started: the app is closing";
    return true;
}

void ZcashWalletUiBackend::release() {
    if (m_held > 0) --m_held;
    if (!m_unloading || m_held > 0 || m_unloadDone) return;
    m_unloadDone = true;
    unloadFinished();
}

void ZcashWalletUiBackend::withdrawOnUnload(const QString &handle, const QString &receipt) {
    if (handle.isEmpty() || !isContextReady()) return;
    hold();
    modules().bind_intents(kIntentsModule).cancelAsyncResult(handle, receipt,
        [this](logos::AsyncResult<QString>) { QTimer::singleShot(0, this, [this] { release(); }); }, Timeout(kUnloadCallMs));
}

void ZcashWalletUiBackend::withdraw(const QString &handle, const QString &receipt) {
    if (handle.isEmpty() || !isContextReady()) return;
    modules().bind_intents(kIntentsModule).cancelAsync(handle, receipt, [](QString) {}, Timeout(kIntentsCallMs));
}

// ---- intents this app asks for through intents_module ----------------------------------------
// The only path: the view no longer asks on Basecamp's QML intent path.

void ZcashWalletUiBackend::askTorManage() {
    askIntent(QStringLiteral("tor.manage"), QJsonObject{});
}

void ZcashWalletUiBackend::askNodeConfigure(QString network) {
    askIntent(QStringLiteral("zcash.node.configure"), QJsonObject{{"network", network}});
}

void ZcashWalletUiBackend::askZakuraConfigure(QString network) {
    askIntent(QStringLiteral("zcash.zakura.configure"), QJsonObject{{"network", network}});
}

void ZcashWalletUiBackend::askIntent(const QString &intent, const QJsonObject &params) {
    Ask &ask = m_asks[intent];
    // The request this one replaces is withdrawn: now if it is open, else when its reply comes.
    withdraw(ask.handle, ask.receipt);
    const int number = ++ask.number;
    ask.handle.clear();
    ask.receipt.clear();
    if (m_unloading || !isContextReady()) { finishAsk(intent, QStringLiteral("failed")); return; }
    ask.asking.sent(number);
    modules().bind_intents(kIntentsModule).requestAsyncResult(intent, compact(params),
        [this, intent, number](logos::AsyncResult<QString> reply) {
            const bool answered = reply.ok();
            const QJsonObject r = parse(reply.value);
            QTimer::singleShot(0, this, [this, intent, number, answered, r] { asked(intent, number, answered, r); });
        },
        Timeout(kIntentsCallMs));
}

// request()'s reply to ask `number`.
void ZcashWalletUiBackend::asked(const QString &intent, int number, bool answered, const QJsonObject &r) {
    Ask &ask = m_asks[intent];
    const QString handle = r.value("handle").toString();
    const QString receipt = r.value("receipt").toString();
    const bool awaited = ask.asking.replied(number);  // by the close
    switch (requestReply(number, ask.number, answered, r.value("ok").toBool(), !handle.isEmpty())) {
    case RequestReply::Withdraw:
        if (awaited) withdrawOnUnload(handle, receipt);
        else withdraw(handle, receipt);
        break;
    case RequestReply::Ignore:
        break;
    case RequestReply::Ended: {
        const QString why = answered ? r.value("error").toString() : QString();
        finishAsk(intent, why.isEmpty() ? QStringLiteral("failed") : why);
        break;
    }
    case RequestReply::Waiting:
        ask.handle = handle;
        ask.receipt = receipt;
        fetchAskResult(handle);  // it may have settled before this reply
        break;
    }
    if (awaited) release();
}

// Unsettled, it waits for the settled event; settled twice (event and reply), it ends once.
void ZcashWalletUiBackend::fetchAskResult(const QString &handle, int attempt) {
    if (handle.isEmpty() || !isContextReady()) return;
    for (auto it = m_asks.cbegin(); it != m_asks.cend(); ++it) {
        if (it->handle != handle) continue;
        const QString intent = it.key();
        modules().bind_intents(kIntentsModule).resultAsyncResult(handle, it->receipt,
            [this, intent, handle, attempt](logos::AsyncResult<QString> reply) {
                const bool answered = reply.ok();
                const QJsonObject r = parse(reply.value);
                QTimer::singleShot(0, this, [this, intent, handle, attempt, answered, r] {
                    if (m_asks.value(intent).handle != handle) return;
                    switch (resultReply(answered, r.value("ok").toBool(), r.value("state").toString().toStdString(),
                                        attempt, kAnswerAttempts)) {
                    case ResultReply::Pending:
                        return;
                    case ResultReply::ReadAgain:
                        QTimer::singleShot(kAnswerRetryMs * attempt, this,
                                           [this, handle, attempt] { fetchAskResult(handle, attempt + 1); });
                        return;
                    case ResultReply::Failed:
                        // It may still be open in intents_module, and nothing will read it now.
                        withdraw(handle, m_asks.value(intent).receipt);
                        finishAsk(intent, QStringLiteral("failed"));
                        return;
                    case ResultReply::Settled:
                        break;
                    }
                    const QJsonObject result = r.value("result").toObject();
                    const QString error = result.value("error").toString();
                    finishAsk(intent, result.value("ok").toBool() ? QStringLiteral("ok")
                                      : error.isEmpty()            ? QStringLiteral("failed")
                                                                   : error);
                });
            },
            Timeout(kIntentsCallMs));
        return;
    }
}

void ZcashWalletUiBackend::finishAsk(const QString &intent, const QString &outcome) {
    Ask &ask = m_asks[intent];
    ask.handle.clear();
    ask.receipt.clear();
    qInfo().noquote() << "zcash_wallet_ui:" << intent << "asked:" << outcome;
    emit intentAsked(intent, outcome);
}
