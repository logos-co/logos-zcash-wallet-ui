#pragma once

#include <atomic>
#include <functional>

#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QVariantList>

#include "rep_zcash_wallet_ui_source.h"
#include "logos_module_context.h"
#include "intent_replies.h"
#include "unlock_book.h"

// The Zcash wallet's C++ half: every zcash_wallet_backend call is made here; the QML renders.
// It runs as the core module zcash_wallet_ui_backend.
// m_readPoll backs up the backend's events; m_jobPoll follows a wallet job, m_sendPoll a send,
// m_migrationJobPoll a migration step.
class ZcashWalletUiBackend : public ZcashWalletUiSimpleSource,
                             public LogosModuleContext
{
public:
    void refresh() override;
    void clearAndRefresh() override;
    void dismissUnlock(QString request) override;

    /// intents_module's delivery, through the generated glue, which takes it from
    /// intents_module only. zcash.accounts.manage is answered on arrival;
    /// zcash.wallet.unlock once the open the person sends for it settles. One taken while the
    /// app closes is answered cancelled, and the close waits for each one's answer; once the close
    /// is done, one is refused.
    QString deliver(const QString &dispatch, const QString &intent, const QString &paramsJson,
                    const QString &requester);

    void askTorManage() override;
    void askNodeConfigure(QString network) override;
    void askZakuraConfigure(QString network) override;

    void setActiveNetwork(QString network) override;
    void openWallet(QString name, QString password) override;
    void createWallet(QString name, QString password) override;
    void restoreWallet(QString name, QString password, QString phrase, int birthdayHeight) override;
    void changePassword(QString oldPassword, QString newPassword) override;
    QString revealSeed(QString password) override;
    QString exportViewingKey(QString password) override;
    void closeWallet() override;

    void prepareSend(QString recipient, QString amountZec, QString memo, bool allowMixedPools) override;
    void shieldAddress(QString address) override;
    void approveSend(QString password) override;
    void cancelSend() override;
    void dismissSend() override;

    void planMigration() override;
    void migrateNow() override;
    void approveMigration(QString password) override;
    void pauseMigration() override;
    void resumeMigration() override;
    void cancelMigration() override;
    bool dismissMigrationPlan() override;

    void newAddress() override;
    QString addressValid(QString text) override;
    void refreshHistory() override;
    void showHistoryPage(int page) override;
    QString setTorUse(QString mode) override;
    QString setProxy(QString proxy) override;
    QString addServer(QString address, QString name) override;
    QString removeServer(QString id) override;
    QString setServerEnabled(QString id, bool enabled) override;
    QString setServerTor(QString id, bool tor) override;
    QString setLocalNode(bool enabled) override;
    QString setLocalNodeModule(QString module) override;
    QString setPrunedFallback(bool on) override;
    QString setChainSource(QString source) override;
    QString setOwnServer(QString address, bool tor) override;
    QString setLocalSends(QString via) override;
    QString applyPreset(QString name) override;
    void watchServers(bool on) override;
    void refreshLocalNode() override;

protected:
    void onContextReady() override;
    // The app is closing: the deliveries it holds are answered `cancelled`, and its asks
    // withdrawn. Done once every delivery's answer and every withdrawal has settled, or just
    // before the host stops waiting.
    LogosShutdown aboutToUnload() override;

private:
    void say(const QString &line);
    bool ok(const QString &reply, const QString &context);
    void unsay(const QString &context);
    bool walletOpen() const;
    QString editServers(const std::function<QString(QJsonArray &)> &edit);
    QString settingsChange(const QString &reply);
    QString callByName(const char *method, const QVariantList &args, bool *unknown = nullptr);
    QString settingsByName(const char *method, const QVariantList &args);
    // `periodic`: a poll's or an event's read, which waits for one of its kind already out.
    void loadTorUse(bool periodic = false);
    void loadStatus(bool periodic = false);
    void loadRegistry(bool periodic = false);
    void loadSync(bool periodic = false);
    void loadBalances(bool periodic = false);
    void loadReceive(bool periodic = false);
    void loadServers(bool periodic = false);
    void loadServerHealth(bool periodic = false);
    void clearWalletReads();
    // `quiet`: a re-read nobody asked for, periodic too.
    void readHistory(bool quiet);
    // The backend's calls are synchronous and nest: a timer or an event can start a read while
    // another is out, and the older one's reply lands last, over the newer.
    enum ReadKind { StatusRead, RegistryRead, SyncRead, BalancesRead, ReceiveRead, ServersRead, HealthRead,
                    TorUseRead, HistoryRead, ReadKinds };
    struct ReadTicket { ReadKind kind = StatusRead; quint64 n = 0; quint64 gen = 0; quint64 wallet = 0; };
    // A periodic read isn't started while one of its kind is out; one an action needs is. False:
    // not started.
    bool beginRead(ReadKind kind, bool periodic, ReadTicket &ticket);
    // Its reply came: true when it still applies, as the newest read of its kind started, and
    // none started before a network switch or a saved setting, or, for the open wallet's reads,
    // before another wallet or none was open.
    bool endRead(const ReadTicket &ticket);
    void syncHistoryToHeight();
    void track(const QString &reply, const QString &kind, const QString &name);
    void pollJob();
    bool clearSettledSend();
    void startSend(const QString &reply);
    void adoptSend(const QString &id);
    void recoverSend();
    void pollSend();
    void loadMigration();
    void applyMigrationEvent(const QString &payload);
    bool migrationLive() const;
    bool migrationIdle();
    // A step's call is out: no other step starts, and migrationJobKind shows it before its job id.
    void startMigrationStep(const QString &kind, const std::function<QString()> &call);
    void trackMigration(const QString &reply, const QString &kind);
    void pollMigrationJob();
    void dropPlan();
    QString qrModulesJson(const QString &text) const;
    // `epoch`: m_intentsEpoch when it was delivered.
    void takeUnlock(const QString &dispatch, const QString &wallet, const QString &requester, quint64 epoch);
    void answerUnlocks(const UnlockBook::Answers &answers);
    qint64 unlockNow();
    // Ends a delivery: its answer is settled once intents_module replied, or its last try failed.
    void respondIntent(const QString &dispatch, bool ok, const QString &error);
    // One try at handing intents_module an answer. A reply either way is final; a call that got
    // no reply is tried again, a few times. `last`: no try after this one (the app closes).
    void sendIntentAnswer(const QString &dispatch, bool ok, const QString &error, int attempt, bool last);
    // intents_module started over, or went away for good (`gone`): the requests it delivered and
    // the asks it held are gone.
    void intentsRestarted(bool gone);
    // The app is closing: `what` doesn't start, and the log says so.
    bool closing(const char *what) const;
    // The close waits for a withdrawal, briefly.
    void withdrawOnUnload(const QString &handle, const QString &receipt);
    // A delivery taken, or a call the close waits for: held until it settles. The close is done
    // when nothing is held.
    void hold() { ++m_held; }
    void release();
    // The host's grace is nearly up: the close is done, whatever is still out.
    void unloadDeadline();
    // A request intents_module took that nobody waits for any more.
    void withdraw(const QString &handle, const QString &receipt);
    void askIntent(const QString &intent, const QJsonObject &params);
    void asked(const QString &intent, int number, bool answered, const QJsonObject &reply);
    // A read with no reply is tried again, a few times, before the ask ends as failed.
    void fetchAskResult(const QString &handle, int attempt = 1);
    void finishAsk(const QString &intent, const QString &outcome);

    QTimer m_readPoll;
    quint64 m_readSeq[ReadKinds] = {};
    int m_readsOut[ReadKinds] = {};
    // Bumped by a network switch and by a saved setting: a read started before then is stale.
    quint64 m_readGen = 0;
    // Bumped when another wallet, or none, is open.
    quint64 m_walletGen = 0;
    // job_status() and send_status() are read one at a time; a reply for a job or send no longer
    // followed is dropped.
    bool m_jobReading = false;
    bool m_sendReading = false;
    bool m_migrationJobReading = false;
    QTimer m_jobPoll;
    QTimer m_sendPoll;
    QTimer m_migrationJobPoll;
    QString m_pendingName;
    QString m_qrShieldedFor;
    QString m_qrTransparentFor;
    QElapsedTimer m_healthReadAge;
    QString m_migrationJobId;
    bool m_migrationStarting = false;
    // The plan under review; approval sends these, never anything the view holds.
    QString m_planId;
    QString m_planDigest;
    // migration_status() is read asynchronously, one read at a time.
    bool m_migrationReading = false;
    QElapsedTimer m_migrationReadAge;
    // The scanned height the history on screen describes; -1 is "none read".
    qint64 m_historyHeight = -1;
    QElapsedTimer m_historyReadAge;
    bool m_historyHasPending = false;
    // local_node() is read asynchronously, one read at a time.
    bool m_localNodeReading = false;
    QElapsedTimer m_localNodeReadAge;
    // The backend answered tor_use with unknown_method: it predates the setting.
    bool m_torUseUnknown = false;
    bool m_networksKnown = false;
    // The zcash.wallet.unlock deliveries: the one on screen (unlockWallet, unlockRequest), and
    // those waiting on an open. m_unlockExpiry drops the one on screen at intents_module's deadline.
    UnlockBook m_unlocks;
    QTimer m_unlockExpiry;
    QElapsedTimer m_unlockClock;
    // Deliveries taken and not handled yet: they are handled on the next turn of the event loop.
    QSet<QString> m_arriving;
    // Answers whose last try got no reply, until they are sent again.
    struct DueAnswer { bool ok = false; QString error; int attempt = 1; };
    QHash<QString, DueAnswer> m_answersDue;
    // Every delivery taken, from deliver() until its answer settles or it is dropped unanswered,
    // and the close's own calls. The app is closing; it is done once m_held is 0, and from then
    // (m_unloadDone: unloadFinished() called, or Synchronous returned) deliver() refuses.
    int m_held = 0;
    bool m_unloading = false;
    bool m_unloadDone = false;
    QElapsedTimer m_unloadClock;
    // Bumped on the subscription event's own thread as intents_module starts over or goes away:
    // a delivery taken before then has no asker left.
    std::atomic<quint64> m_intentsEpoch{0};
    // The requests this app asked, one per intent; `number` tells a replaced one's replies, and
    // `asking` holds those whose request() reply hasn't come.
    struct Ask { int number = 0; QString handle; QString receipt; Asking asking; };
    QHash<QString, Ask> m_asks;
};
