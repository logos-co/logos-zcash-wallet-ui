#pragma once

#include <functional>

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>

#include "rep_zcash_wallet_ui_source.h"
#include "logos_module_context.h"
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
    /// zcash.wallet.unlock once the open the person sends for it settles.
    QString deliver(const QString &dispatch, const QString &intent, const QString &paramsJson,
                    const QString &requester);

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
    void dismissMigrationPlan() override;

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
    QString setChainSource(QString source) override;
    QString setOwnServer(QString address, bool tor) override;
    QString setLocalSends(QString via) override;
    QString applyPreset(QString name) override;
    void watchServers(bool on) override;
    void refreshLocalNode() override;

protected:
    void onContextReady() override;

private:
    void say(const QString &line);
    bool ok(const QString &reply, const QString &context);
    bool walletOpen() const;
    QString editServers(const std::function<QString(QJsonArray &)> &edit);
    QString settingsChange(const QString &reply);
    QString callByName(const char *method, const QVariantList &args, bool *unknown = nullptr);
    QString settingsByName(const char *method, const QVariantList &args);
    void loadTorUse();
    void loadStatus();
    void loadRegistry();
    void loadSync();
    void loadBalances();
    void loadReceive();
    void loadServers();
    void loadServerHealth();
    void clearWalletReads();
    void readHistory(bool quiet);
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
    void trackMigration(const QString &reply, const QString &kind);
    void pollMigrationJob();
    void dropPlan();
    QString qrModulesJson(const QString &text) const;
    void takeUnlock(const QString &dispatch, const QString &wallet, const QString &requester);
    void answerUnlocks(const UnlockBook::Answers &answers);
    void respondIntent(const QString &dispatch, bool ok, const QString &error);

    QTimer m_readPoll;
    QTimer m_jobPoll;
    QTimer m_sendPoll;
    QTimer m_migrationJobPoll;
    QString m_pendingName;
    QString m_qrShieldedFor;
    QString m_qrTransparentFor;
    QElapsedTimer m_healthReadAge;
    QString m_migrationJobId;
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
    // The zcash.wallet.unlock deliveries: the one on screen (unlockWallet, unlockRequest), and
    // those waiting on an open. m_unlockExpiry drops the one on screen at intents_module's deadline.
    UnlockBook m_unlocks;
    QTimer m_unlockExpiry;
};
