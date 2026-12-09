// ZcashWalletUiBackend's slots and deliveries, driven end to end against a fake
// zcash_wallet_backend and intents_module (fakes/logos_sdk.h). An answer to intents_module ends
// another app's request, so it has to arrive, and the app's close has to wait for it.
#include <QtTest>

#include "logos_sdk.h"
#include "zcash_wallet_ui_backend.h"

namespace {
QJsonObject parse(const QString &s) { return QJsonDocument::fromJson(s.toUtf8()).object(); }
const QString kTaken = QStringLiteral("{\"ok\":true}");
const QString kOpen = QStringLiteral("{\"ok\":true,\"open\":true,\"name\":\"w\"}");
const QString kUnlockW = QStringLiteral("{\"wallet\":\"w\"}");

QStringList g_log;
QtMessageHandler g_prev = nullptr;
void capture(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    g_log << message;
    if (g_prev) g_prev(type, context, message);
}
bool logged(const QString &text) {
    for (const QString &l : g_log)
        if (l.contains(text)) return true;
    return false;
}
}

class BackendTest : public QObject {
    Q_OBJECT

    LogosModules *m = nullptr;
    ZcashWalletUiBackend *b = nullptr;
    int finished = 0;

    FakeWalletBackend &wallet() { return m->zcash_wallet_backend; }
    FakeIntents &intents() { return m->intents; }
    void start() {
        b->_logosCoreSetLogosModulesPtr_(m);
        b->_logosCoreSetUnloadFinished_([this] { ++finished; });
        b->_logosCoreSetContext_({}, {}, {});
    }
    LogosShutdown unload() { return b->_logosCoreAboutToUnload_(); }
    int answers(const QString &dispatch) const {
        int n = 0;
        for (const FakeIntents::Respond &r : m->intents.responds) n += r.dispatch == dispatch;
        return n;
    }
    FakeIntents::Respond answer(const QString &dispatch) const {
        for (const FakeIntents::Respond &r : m->intents.responds)
            if (r.dispatch == dispatch) return r;
        return {};
    }
    // An unlock for `wallet` on screen, as delivered with `dispatch`.
    void unlockOnScreen(const QString &dispatch, const QString &wallet = QStringLiteral("w")) {
        const QString params = QStringLiteral("{\"wallet\":\"%1\"}").arg(wallet);
        QCOMPARE(b->deliver(dispatch, "zcash.wallet.unlock", params, "probe_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(b->unlockRequest(), dispatch, 5000);
    }

private slots:
    void init() {
        m = new LogosModules;
        b = new ZcashWalletUiBackend;
        finished = 0;
        g_log.clear();
        g_prev = qInstallMessageHandler(capture);
    }
    void cleanup() {
        qInstallMessageHandler(g_prev);
        delete b;
        delete m;
    }

    // ---- answers to intents_module ----

    // zcash.accounts.manage is a hand-off: answered ok on arrival, and the view told.
    void aHandOffIsAnsweredOnArrival() {
        start();
        QSignalSpy shown(b, SIGNAL(accountsManageRequested()));
        QCOMPARE(b->deliver("d1", "zcash.accounts.manage", "{}", "probe_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(intents().responds.size(), 1, 5000);
        QVERIFY(answer("d1").ok);
        QCOMPARE(shown.count(), 1);
    }

    // An answer whose call got no reply is sent again, and one intents_module refused is not.
    void anAnswerIsSentAgainOnlyWhenItsCallFailed() {
        start();
        intents().replies = {FakeIntents::Fail};
        b->deliver("d2", "zcash.accounts.manage", "{}", "probe_backend");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d2"), 2, 8000);
        intents().replies = {FakeIntents::Refuse};
        b->deliver("d3", "zcash.accounts.manage", "{}", "probe_backend");
        QTRY_VERIFY_WITH_TIMEOUT(logged("intents_module did not take the answer to d3"), 5000);
        QTest::qWait(2500);
        QCOMPARE(answers("d3"), 1);
        QCOMPARE(answers("d2"), 2);
    }

    // zcash.wallet.unlock through the backend's slots: on screen, then the person's open answers it.
    void anUnlockIsAnsweredByItsOpen() {
        start();
        QSignalSpy shown(b, SIGNAL(unlockRequested(QString,QString)));
        unlockOnScreen("d4");
        QCOMPARE(shown.count(), 1);
        QCOMPARE(b->unlockWallet(), QStringLiteral("w"));
        wallet().answer("open_wallet", "{\"ok\":true,\"jobId\":\"j1\"}");
        wallet().answer("job_status", "{\"ok\":true,\"state\":\"running\"}");
        b->openWallet("w", "pw");
        QCOMPARE(b->unlockRequest(), QString());  // on the open now
        QVERIFY(intents().responds.isEmpty());
        wallet().answer("wallet_status", kOpen);
        wallet().answer("job_status", "{\"ok\":true,\"state\":\"done\",\"result\":{\"name\":\"w\"}}");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d4"), 1, 5000);
        QVERIFY(answer("d4").ok);
    }

    // ---- the close waits for every delivery the backend took, until its answer is settled ----

    // Taken, its turn not come yet: answered cancelled, and the close waits for that answer.
    void aCloseRightAfterADeliveryWaitsForItsAnswer() {
        start();
        QCOMPARE(b->deliver("d5", "zcash.wallet.unlock", kUnlockW, "probe_backend"), kTaken);
        intents().replies = {FakeIntents::Hold};
        QCOMPARE(int(unload()), int(LogosShutdown::Asynchronous));
        QTRY_COMPARE_WITH_TIMEOUT(answers("d5"), 1, 5000);
        QCOMPARE(answer("d5").error, QStringLiteral("cancelled"));
        QTest::qWait(200);
        QCOMPARE(finished, 0);
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(finished, 1, 5000);
        QTest::qWait(200);
        QCOMPARE(answers("d5"), 1);
        QCOMPARE(b->unlockRequest(), QString());
    }

    // An answer sent before the close, its reply still to come: the close waits for it. It used to
    // report itself done at once, and the host could tear the backend down under the answer.
    void theCloseWaitsForAnAnswerInFlight() {
        start();
        intents().replies = {FakeIntents::Hold};
        b->deliver("d6", "zcash.accounts.manage", "{}", "probe_backend");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d6"), 1, 5000);
        QCOMPARE(int(unload()), int(LogosShutdown::Asynchronous));
        QTest::qWait(200);
        QCOMPARE(finished, 0);
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(finished, 1, 5000);
        QCOMPARE(answers("d6"), 1);
    }

    // One in flight whose call fails while the app closes gets one last, short try, which the close
    // waits for. It used to be dropped: the close had already reported itself done.
    void anAnswerThatFailsDuringTheCloseIsTriedOnceMore() {
        start();
        intents().replies = {FakeIntents::HoldFail, FakeIntents::Hold};
        b->deliver("d7", "zcash.accounts.manage", "{}", "probe_backend");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d7"), 1, 5000);
        QCOMPARE(int(unload()), int(LogosShutdown::Asynchronous));
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(answers("d7"), 2, 5000);
        QCOMPARE(intents().responds.last().timeoutMs, 2000);
        QCOMPARE(finished, 0);
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(finished, 1, 5000);
        QCOMPARE(answers("d7"), 2);
    }

    // logos_host waits 10 s for the close. An answer sent before it with the full 10 s timeout, then
    // a last 2 s try, outlasted that: the close ends at 9 s whatever is still out.
    void theCloseEndsInsideTheHostsGrace() {
        start();
        intents().replies = {FakeIntents::Hold};
        b->deliver("d8", "zcash.accounts.manage", "{}", "probe_backend");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d8"), 1, 5000);
        QCOMPARE(intents().responds.first().timeoutMs, 10000);
        QElapsedTimer clock;
        clock.start();
        QCOMPARE(int(unload()), int(LogosShutdown::Asynchronous));
        QTRY_COMPARE_WITH_TIMEOUT(finished, 1, 12000);
        QVERIFY2(clock.elapsed() >= 8500 && clock.elapsed() < 10000, qPrintable(QString::number(clock.elapsed())));
        intents().release();  // the reply, too late
        QTest::qWait(200);
        QCOMPARE(finished, 1);
        QCOMPARE(b->deliver("d9", "zcash.accounts.manage", "{}", "probe_backend"), QStringLiteral("{\"ok\":false}"));
    }

    // An answer whose call fails late in the close gets no last try that couldn't settle in time.
    void noLastTryStartsThatCouldNotSettleInTime() {
        start();
        intents().replies = {FakeIntents::HoldFail};
        b->deliver("d10", "zcash.accounts.manage", "{}", "probe_backend");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d10"), 1, 5000);
        QCOMPARE(int(unload()), int(LogosShutdown::Asynchronous));
        QTest::qWait(7200);  // 7.2 s + a 2 s try is past the 9 s the close has
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(finished, 1, 1000);
        QCOMPARE(answers("d10"), 1);
    }

    // A delivery while the close waits is taken and answered cancelled. One after the close is done
    // is refused: the host may tear the backend down before its answer goes out.
    void aDeliveryWhileClosingIsAnsweredCancelled() {
        start();
        unlockOnScreen("d8");
        intents().replies = {FakeIntents::Hold};
        QCOMPARE(int(unload()), int(LogosShutdown::Asynchronous));
        QCOMPARE(b->deliver("d9", "zcash.wallet.unlock", kUnlockW, "probe_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(answers("d9"), 1, 5000);
        QCOMPARE(answer("d9").error, QStringLiteral("cancelled"));
        QCOMPARE(finished, 0);
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(finished, 1, 5000);
        QCOMPARE(answer("d8").error, QStringLiteral("cancelled"));
    }

    // Once the last answer the close waited for has settled, the close is done: a delivery then is
    // refused, nothing is sent for it, and the close isn't reported done again.
    void aDeliveryAfterTheCloseIsDoneIsRefused() {
        start();
        intents().replies = {FakeIntents::Hold};
        b->deliver("d15", "zcash.accounts.manage", "{}", "probe_backend");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d15"), 1, 5000);
        QCOMPARE(int(unload()), int(LogosShutdown::Asynchronous));
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(finished, 1, 5000);
        QCOMPARE(b->deliver("d16", "zcash.accounts.manage", "{}", "probe_backend"), QStringLiteral("{\"ok\":false}"));
        QTest::qWait(300);
        QCOMPARE(answers("d16"), 0);
        QCOMPARE(finished, 1);
        QVERIFY(logged("refused zcash.accounts.manage for probe_backend as the app has closed"));
    }

    // The same after a close that was done at once (Synchronous).
    void aDeliveryAfterASynchronousCloseIsRefused() {
        start();
        QCOMPARE(int(unload()), int(LogosShutdown::Synchronous));
        QCOMPARE(b->deliver("d17", "zcash.wallet.unlock", kUnlockW, "probe_backend"), QStringLiteral("{\"ok\":false}"));
        QTest::qWait(300);
        QCOMPARE(answers("d17"), 0);
        QCOMPARE(b->unlockRequest(), QString());
        QCOMPARE(finished, 1);
    }

    // Several at once: each answered once, and the close done only when every answer is settled.
    void everyDeliveryHeldAtTheCloseIsAnsweredOnce() {
        start();
        unlockOnScreen("d11");
        wallet().answer("open_wallet", "{\"ok\":true,\"jobId\":\"j1\"}");
        wallet().answer("job_status", "{\"ok\":true,\"state\":\"running\"}");
        b->openWallet("w", "pw");  // d11 waits on the open now
        unlockOnScreen("d12", "x");
        intents().replies = {FakeIntents::Hold};
        b->deliver("d13", "zcash.accounts.manage", "{}", "probe_backend");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d13"), 1, 5000);
        b->deliver("d14", "zcash.accounts.manage", "{}", "probe_backend");  // its turn not come yet
        QCOMPARE(int(unload()), int(LogosShutdown::Asynchronous));
        QTRY_COMPARE_WITH_TIMEOUT(intents().responds.size(), 4, 5000);
        for (const QString &d : {QStringLiteral("d11"), QStringLiteral("d12"), QStringLiteral("d14")}) {
            QCOMPARE(answers(d), 1);
            QCOMPARE(answer(d).error, QStringLiteral("cancelled"));
        }
        QTest::qWait(300);
        QCOMPARE(finished, 0);  // d13's answer is still out
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(finished, 1, 5000);
        QTest::qWait(300);
        QCOMPARE(intents().responds.size(), 4);
        QCOMPARE(finished, 1);
    }

    // Nothing held: the close is done at once.
    void aCloseWithNothingHeldIsSynchronous() {
        start();
        QCOMPARE(int(unload()), int(LogosShutdown::Synchronous));
    }

    // ---- reads: one of a kind out at a time, and no reply older than the newest applies ----
    // The backend's calls are synchronous and nest, so a read that waits lets the timers and the
    // person's slots run inside it, and its reply lands after theirs.

    // The read poll retries Tor use every 3 s while it is unread; a read still out started another.
    void aPollStartsNoReadWhileOneIsOut() {
        wallet().slow("tor_use", 3500, [] { return QStringLiteral("{\"ok\":true,\"torUse\":\"all\"}"); });
        start();  // refresh() reads Tor use, slowly; the poll fires meanwhile
        QCOMPARE(wallet().mostInFlight.value("tor_use"), 1);
        QCOMPARE(parse(b->torUseJson()).value("torUse").toString(), QStringLiteral("all"));
    }

    // A read out when the person saves lands after the save's own read: it put the old choice back.
    void aReadOlderThanASaveIsDropped() {
        QString stored = QStringLiteral("none"), refused = QStringLiteral("not saved");
        int reads = 0;
        wallet().answers["tor_use"] = [this, &stored, &refused, &reads](const QVariantList &) {
            const QString reply = QStringLiteral("{\"ok\":true,\"torUse\":\"%1\"}").arg(stored);
            if (++reads == 1) refused = b->setTorUse("all");  // saved while the first read is out
            return reply;
        };
        wallet().answers["set_tor_use"] = [&stored](const QVariantList &a) {
            stored = a.value(0).toString();
            return QStringLiteral("{\"ok\":true}");
        };
        start();
        QCOMPARE(refused, QString());
        QCOMPARE(reads, 2);
        QCOMPARE(parse(b->torUseJson()).value("torUse").toString(), QStringLiteral("all"));
    }

    // A read out when the network switches describes the old one.
    void aReadFromBeforeANetworkSwitchIsDropped() {
        QString network = QStringLiteral("mainnet");
        bool switched = false;
        wallet().answers["servers"] = [this, &network, &switched](const QVariantList &) {
            const QString reply = QStringLiteral("{\"ok\":true,\"network\":\"%1\"}").arg(network);
            if (!switched) { switched = true; b->setActiveNetwork("testnet"); }
            return reply;
        };
        wallet().answers["set_active_network"] = [&network](const QVariantList &a) {
            network = a.value(0).toString();
            return QStringLiteral("{\"ok\":true}");
        };
        start();
        QCOMPARE(parse(b->serversJson()).value("network").toString(), QStringLiteral("testnet"));
    }

    // A server edit reads the list, then writes it to the network active then. A switch while the
    // read is out would write mainnet's list, Tor choices included, to testnet.
    void aServerEditStopsAtANetworkSwitch() {
        start();
        QString network = QStringLiteral("mainnet");
        bool switchNow = true;
        wallet().answers["servers"] = [this, &network, &switchNow](const QVariantList &) {
            const QString reply = QStringLiteral("{\"ok\":true,\"servers\":[{\"id\":\"%1-a\"}]}").arg(network);
            if (switchNow) { switchNow = false; b->setActiveNetwork("testnet"); }
            return reply;
        };
        wallet().answers["set_active_network"] = [&network](const QVariantList &a) {
            network = a.value(0).toString();
            return QStringLiteral("{\"ok\":true}");
        };
        QVERIFY(!b->setServerEnabled("mainnet-a", false).isEmpty());
        QCOMPARE(wallet().count("set_servers"), 0);
    }

    // Two edits at once: the later write would undo the earlier one.
    void aServerEditStopsAtAnotherSave() {
        start();
        bool saveNow = true;
        QString inner = QStringLiteral("not run");
        wallet().answers["servers"] = [this, &saveNow, &inner](const QVariantList &) {
            if (saveNow) { saveNow = false; inner = b->setServerTor("a", false); }
            return QStringLiteral("{\"ok\":true,\"servers\":[{\"id\":\"a\"}]}");
        };
        QVERIFY(!b->setServerEnabled("a", false).isEmpty());
        QCOMPARE(inner, QString());
        QCOMPARE(wallet().count("set_servers"), 1);  // the inner save's, unchanged by the outer
        for (const FakeWalletBackend::Call &c : wallet().calls)
            if (c.method == QLatin1String("set_servers")) QVERIFY(c.args.value(0).toString().contains("\"direct\":true"));
    }

    void aServerEditStopsWhenTheCloseBegins() {
        start();
        bool closeNow = true;
        wallet().answers["servers"] = [this, &closeNow](const QVariantList &) {
            if (closeNow) { closeNow = false; unload(); }
            return QStringLiteral("{\"ok\":true,\"servers\":[{\"id\":\"a\"}]}");
        };
        QCOMPARE(b->setServerEnabled("a", false), QStringLiteral("The app is closing."));
        QCOMPARE(wallet().count("set_servers"), 0);
    }

    void theRegistryReadStopsWhenTheCloseBegins() {
        wallet().answers["list_networks"] = [this](const QVariantList &) {
            unload();
            return QStringLiteral("{\"ok\":true}");
        };
        start();
        QCOMPARE(wallet().count("list_networks"), 1);
        QCOMPARE(wallet().count("list_wallets"), 0);
    }

    // The wallet closes while its receive address is read: the reply would put the closed wallet's
    // address and QR code back.
    void aReceiveReadOutAsTheWalletClosesIsDropped() {
        wallet().answer("wallet_status", kOpen);
        start();
        bool closeNow = true;
        wallet().answers["receive_info"] = [this, &closeNow](const QVariantList &) {
            if (closeNow) {
                closeNow = false;
                wallet().answer("wallet_status", "{\"ok\":true,\"open\":false}");
                b->refresh();  // the close settling
            }
            return QStringLiteral("{\"ok\":true,\"unified\":\"u1closed\",\"transparent\":\"t1closed\"}");
        };
        wallet().answer("new_address", "{\"ok\":true}");
        b->newAddress();
        QVERIFY(!parse(b->statusJson()).value("open").toBool());
        QCOMPARE(b->receiveJson(), QString());
        QCOMPARE(b->shieldedQrJson(), QString());
        QCOMPARE(b->transparentQrJson(), QString());
    }

    // Another wallet opens while the last one's balances are read, with no closed status between.
    // The poll reads the new status, and skips its balances read while this one is out.
    void aBalanceReadForTheLastWalletIsDropped() {
        wallet().answer("wallet_status", kOpen);
        start();
        wallet().slow("balances", 3500, [] { return QStringLiteral("{\"ok\":true,\"ready\":false,\"who\":\"w\"}"); },
                      [this] { wallet().answer("wallet_status", "{\"ok\":true,\"open\":true,\"name\":\"w2\"}"); });
        b->refresh();
        QCOMPARE(parse(b->statusJson()).value("name").toString(), QStringLiteral("w2"));
        QVERIFY(parse(b->balancesJson()).value("who").toString() != QLatin1String("w"));
    }

    // Another wallet opened elsewhere and its events were missed: the poll's status read clears the
    // last one's reads, and has to read Receive and the migration again itself.
    void thePollReadsTheNextWalletAfterAMissedSwitch() {
        wallet().answer("wallet_status", kOpen);
        start();
        wallet().answer("wallet_status", "{\"ok\":true,\"open\":true,\"name\":\"w2\"}");
        wallet().answer("receive_info", "{\"ok\":true,\"unified\":\"u1w2\",\"transparent\":\"t1w2\"}");
        wallet().answer("migration_status", "{\"ok\":true,\"status\":\"idle\"}");
        QTRY_COMPARE_WITH_TIMEOUT(parse(b->statusJson()).value("name").toString(), QStringLiteral("w2"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(parse(b->receiveJson()).value("unified").toString(), QStringLiteral("u1w2"), 2000);
        QTRY_COMPARE_WITH_TIMEOUT(parse(b->migrationJson()).value("status").toString(), QStringLiteral("idle"), 2000);
    }

    // The same, noticed by an unlock's status read.
    void anUnlockReadsTheNextWalletAfterAMissedSwitch() {
        wallet().answer("wallet_status", kOpen);
        start();
        wallet().answer("wallet_status", "{\"ok\":true,\"open\":true,\"name\":\"w2\"}");
        wallet().answer("receive_info", "{\"ok\":true,\"unified\":\"u1w2\",\"transparent\":\"t1w2\"}");
        QCOMPARE(b->deliver("d42", "zcash.wallet.unlock", "{\"wallet\":\"w2\"}", "probe_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(answers("d42"), 1, 2000);
        QVERIFY(answer("d42").ok);
        QTRY_COMPARE_WITH_TIMEOUT(parse(b->receiveJson()).value("unified").toString(), QStringLiteral("u1w2"), 2000);
    }

    // A job's status read waits; job_finished started another meanwhile, and both settled the job.
    void aJobIsReadOneReadAtATime() {
        start();
        wallet().answer("open_wallet", "{\"ok\":true,\"jobId\":\"j1\"}");
        wallet().slow("job_status", 1000,
                      [] { return QStringLiteral("{\"ok\":true,\"state\":\"failed\",\"error\":\"invalid password\"}"); },
                      [this] { if (wallet().count("job_status") == 1) wallet().jobFinished("j1", "failed"); });
        b->openWallet("w", "pw");
        const int refreshes = wallet().count("list_wallets");
        QTRY_VERIFY_WITH_TIMEOUT(!b->busy(), 10000);
        QTest::qWait(1500);
        QCOMPARE(wallet().mostInFlight.value("job_status"), 1);
        QCOMPARE(wallet().count("list_wallets") - refreshes, 1);  // settled once
        QCOMPARE(parse(b->lastJobJson()).value("state").toString(), QStringLiteral("failed"));
    }

    // A send's status read that lands after the person dismissed it put it back on screen.
    void aSendReadAfterItLeftTheScreenIsDropped() {
        start();
        wallet().answer("prepare_send", "{\"ok\":true,\"requestId\":\"s1\"}");
        bool dismissed = false;
        wallet().answers["send_status"] = [this, &dismissed](const QVariantList &) {
            if (!dismissed) { dismissed = true; b->dismissSend(); }
            return QStringLiteral("{\"ok\":true,\"requestId\":\"s1\",\"state\":\"previewed\"}");
        };
        b->prepareSend("u1abc", "0.1", "", false);
        QVERIFY(dismissed);
        QCOMPARE(b->sendRequestId(), QString());
        QCOMPARE(b->sendStatusJson(), QStringLiteral("{}"));
        QTest::qWait(1000);
        QCOMPARE(b->sendStatusJson(), QStringLiteral("{}"));
    }

    // ---- nothing new starts once the app is closing ----

    // A job read out when the close began: its reply starts no refresh, and no poll goes on.
    void aJobReadOutAtTheCloseStartsNothingAfter() {
        start();
        wallet().answer("open_wallet", "{\"ok\":true,\"jobId\":\"j1\"}");
        qsizetype mark = -1;
        wallet().slow("job_status", 300, [] { return QStringLiteral("{\"ok\":true,\"state\":\"done\",\"result\":{\"name\":\"w\"}}"); },
                      [this, &mark] {
                          if (mark >= 0) return;
                          unload();
                          mark = wallet().calls.size();
                      });
        b->openWallet("w", "pw");
        QTRY_VERIFY_WITH_TIMEOUT(mark >= 0, 5000);
        QTest::qWait(4000);
        QCOMPARE(wallet().calls.size(), mark);
        QVERIFY(logged("following the wallet job not started: the app is closing"));
    }

    // The read poll stops with the close, though the close still waits for an answer.
    void theReadPollStopsAtTheClose() {
        start();
        intents().replies = {FakeIntents::Hold};
        b->deliver("d20", "zcash.accounts.manage", "{}", "probe_backend");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d20"), 1, 5000);
        QCOMPARE(int(unload()), int(LogosShutdown::Asynchronous));
        const qsizetype mark = wallet().calls.size();
        QTest::qWait(3500);
        QCOMPARE(wallet().calls.size(), mark);
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(finished, 1, 5000);
    }

    // A slot or an event during the close starts no call to zcash_wallet_backend.
    void slotsAndEventsDuringTheCloseStartNothing() {
        start();
        unload();
        const qsizetype mark = wallet().calls.size();
        b->openWallet("w", "pw");
        b->prepareSend("u1abc", "0.1", "", false);
        b->setActiveNetwork("testnet");
        QCOMPARE(b->setTorUse("all"), QStringLiteral("The app is closing."));
        b->planMigration();
        b->refresh();
        wallet().walletStateChanged("{}");
        wallet().sendStatusChanged("s9", "previewed");
        wallet().jobFinished("j9", "done");
        QTest::qWait(300);
        QCOMPARE(wallet().calls.size(), mark);
        QVERIFY(logged("open not started: the app is closing"));
    }

    // An unlock whose status read was out when the close began: answered cancelled, once, and the
    // close waits for it. It went on screen after the close, unanswered, and the close never ended.
    void anUnlockTakenAsTheCloseBeginsIsAnswered() {
        start();
        bool closed = false;
        wallet().slow("wallet_status", 200, [] { return QStringLiteral("{\"ok\":true,\"open\":false}"); },
                      [this, &closed] {
                          if (closed) return;
                          closed = true;
                          unload();
                      });
        QCOMPARE(b->deliver("d21", "zcash.wallet.unlock", kUnlockW, "probe_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(finished, 1, 5000);
        QCOMPARE(answers("d21"), 1);
        QCOMPARE(answer("d21").error, QStringLiteral("cancelled"));
        QCOMPARE(b->unlockRequest(), QString());
    }

    // ---- the migration ----

    // The review's Cancel while its approval signs: the run goes out on schedule, so the plan stays
    // until the approval settles. It was dropped, and the review closed over a run being signed.
    void aPlanStaysWhileItsApprovalSigns() {
        wallet().answer("wallet_status", kOpen);
        start();
        wallet().answer("prepare_migration", "{\"ok\":true,\"jobId\":\"m1\"}");
        wallet().answer("job_status", "{\"ok\":true,\"state\":\"done\",\"result\":{\"planId\":\"p1\",\"preview\":{\"digest\":\"d1\"}}}");
        b->planMigration();
        QTRY_VERIFY_WITH_TIMEOUT(!b->migrationPlanJson().isEmpty(), 5000);
        wallet().answer("approve_migration", "{\"ok\":true,\"jobId\":\"m2\"}");
        wallet().answer("job_status", "{\"ok\":true,\"state\":\"running\"}");
        b->approveMigration("pw");
        QCOMPARE(b->migrationJobKind(), QStringLiteral("approve"));
        b->dismissMigrationPlan();
        QVERIFY(!b->migrationPlanJson().isEmpty());
        wallet().answer("job_status", "{\"ok\":true,\"state\":\"done\"}");
        QTRY_COMPARE_WITH_TIMEOUT(b->migrationJobKind(), QString(), 5000);
        QCOMPARE(b->migrationPlanJson(), QString());  // approved: the plan is used up
        // With no approval running, Cancel puts the plan away.
        wallet().answer("job_status", "{\"ok\":true,\"state\":\"done\",\"result\":{\"planId\":\"p2\",\"preview\":{\"digest\":\"d2\"}}}");
        b->planMigration();
        QTRY_VERIFY_WITH_TIMEOUT(!b->migrationPlanJson().isEmpty(), 5000);
        b->dismissMigrationPlan();
        QCOMPARE(b->migrationPlanJson(), QString());
    }

    // Cancel, or another step, while approve_migration() itself is out: the job id isn't back yet,
    // and the approval may already sign.
    void aPlanStaysWhileItsApprovalCallIsOut() {
        wallet().answer("wallet_status", kOpen);
        start();
        wallet().answer("prepare_migration", "{\"ok\":true,\"jobId\":\"m1\"}");
        wallet().answer("job_status", "{\"ok\":true,\"state\":\"done\",\"result\":{\"planId\":\"p1\",\"preview\":{\"digest\":\"d1\"}}}");
        b->planMigration();
        QTRY_VERIFY_WITH_TIMEOUT(!b->migrationPlanJson().isEmpty(), 5000);
        wallet().answer("job_status", "{\"ok\":true,\"state\":\"running\"}");
        bool dismissed = true;
        QString kindMeanwhile;
        wallet().answers["approve_migration"] = [this, &dismissed, &kindMeanwhile](const QVariantList &) {
            kindMeanwhile = b->migrationJobKind();
            dismissed = b->dismissMigrationPlan();
            b->planMigration();
            return QStringLiteral("{\"ok\":true,\"jobId\":\"m2\"}");
        };
        b->approveMigration("pw");
        QCOMPARE(kindMeanwhile, QStringLiteral("approve"));
        QVERIFY(!dismissed);
        QCOMPARE(wallet().count("prepare_migration"), 1);
        QCOMPARE(b->migrationJobKind(), QStringLiteral("approve"));
        QVERIFY(!b->migrationPlanJson().isEmpty());
    }

    // A refused approval call leaves no step showing, and Cancel works again.
    void aRefusedApprovalCallEndsTheStep() {
        wallet().answer("wallet_status", kOpen);
        start();
        wallet().answer("prepare_migration", "{\"ok\":true,\"jobId\":\"m1\"}");
        wallet().answer("job_status", "{\"ok\":true,\"state\":\"done\",\"result\":{\"planId\":\"p1\",\"preview\":{\"digest\":\"d1\"}}}");
        b->planMigration();
        QTRY_VERIFY_WITH_TIMEOUT(!b->migrationPlanJson().isEmpty(), 5000);
        wallet().answer("approve_migration", "{\"ok\":false,\"error\":\"wrong password\"}");
        b->approveMigration("pw");
        QCOMPARE(b->migrationJobKind(), QString());
        QCOMPARE(b->migrationError(), QStringLiteral("wrong password"));
        QVERIFY(b->dismissMigrationPlan());
        QCOMPARE(b->migrationPlanJson(), QString());
    }

    // ---- intents_module starting over or going away ----

    // Its subscription abandoned, intents_module is gone for good: an ask it held ends failed, and
    // the unlock on screen comes down unanswered, as when it starts over.
    void anAskEndsWhenIntentsModuleGoesAway() {
        start();
        QSignalSpy asked(b, SIGNAL(intentAsked(QString,QString)));
        b->askTorManage();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QTest::qWait(200);
        QCOMPARE(asked.count(), 0);  // taken, waiting to settle
        unlockOnScreen("d30");
        intents().subscription(logos::SubStatus::Abandoned, 1);
        QTRY_COMPARE_WITH_TIMEOUT(asked.count(), 1, 5000);
        QCOMPARE(asked.at(0).at(0).toString(), QStringLiteral("tor.manage"));
        QCOMPARE(asked.at(0).at(1).toString(), QStringLiteral("failed"));
        QCOMPARE(b->unlockRequest(), QString());
        QCOMPARE(answers("d30"), 0);
        // And the close has nothing left to wait for.
        QCOMPARE(int(unload()), int(LogosShutdown::Synchronous));
    }

    // Gone while request() is still out: the ask ends now, and the gone broker's late reply,
    // taken, is withdrawn rather than followed.
    void anAskStillAskingEndsWhenIntentsModuleGoesAway() {
        start();
        QSignalSpy asked(b, SIGNAL(intentAsked(QString,QString)));
        intents().requestReplies = {FakeIntents::Hold};
        b->askTorManage();
        QCOMPARE(intents().requests.size(), 1);
        intents().subscription(logos::SubStatus::Abandoned, 1);
        QTRY_COMPARE_WITH_TIMEOUT(asked.count(), 1, 5000);
        QCOMPARE(asked.at(0).at(1).toString(), QStringLiteral("failed"));
        intents().release();
        QTRY_VERIFY_WITH_TIMEOUT(intents().cancels.contains("h1"), 5000);
        QTest::qWait(200);
        QCOMPARE(asked.count(), 1);
    }

    // Gone while an unlock reads the wallet's status: intentsRestarted() ran inside that read and
    // missed it, and the prompt went up for an asker that's gone.
    void anUnlockReadingTheStatusAsIntentsModuleGoesAwayIsDropped() {
        start();
        bool goNow = true;
        wallet().answers["wallet_status"] = [this, &goNow](const QVariantList &) {
            if (goNow) {
                goNow = false;
                intents().subscription(logos::SubStatus::Abandoned, 1);
                QTest::qWait(50);
            }
            return QStringLiteral("{\"ok\":true,\"open\":false}");
        };
        QCOMPARE(b->deliver("d40", "zcash.wallet.unlock", kUnlockW, "probe_backend"), kTaken);
        QTest::qWait(300);
        QCOMPARE(b->unlockRequest(), QString());
        QCOMPARE(answers("d40"), 0);
        QCOMPARE(int(unload()), int(LogosShutdown::Synchronous));
    }

    // Started over while request() is out: the ask may have reached the new intents_module, so it
    // is left to its reply.
    void anAskStillAskingSurvivesARestart() {
        start();
        QSignalSpy asked(b, SIGNAL(intentAsked(QString,QString)));
        intents().requestReplies = {FakeIntents::Hold};
        b->askTorManage();
        intents().subscription(logos::SubStatus::Armed, 2);
        QTest::qWait(200);
        QCOMPARE(asked.count(), 0);
        intents().release();
        QTest::qWait(200);
        QCOMPARE(asked.count(), 0);  // taken, waiting to settle
        QVERIFY(!intents().cancels.contains("h1"));
    }

    // An unlock delivered once intents_module has started over is the new one's, and stays.
    void anUnlockAfterIntentsModuleStartedOverIsShown() {
        start();
        intents().subscription(logos::SubStatus::Armed, 2);
        unlockOnScreen("d41");
        QTest::qWait(200);
        QCOMPARE(b->unlockRequest(), QStringLiteral("d41"));
    }

    // ---- a read refused at startup is unread, not empty, and is read again ----

    // logos-basecamp#558: the first reads can be refused while the backend loads. The app said
    // "No wallets on this network yet" and kept every "did not answer" line until Refresh.
    void aRefusedStartupReadIsReadAgainNotShownEmpty() {
        int registryCalls = 0;
        wallet().answers["list_networks"] = [&registryCalls](const QVariantList &) {
            return ++registryCalls <= 1 ? QString()
                                        : QStringLiteral("{\"ok\":true,\"networks\":[\"testnet\"],\"active\":\"testnet\"}");
        };
        int walletsCalls = 0;
        wallet().answers["list_wallets"] = [&walletsCalls](const QVariantList &) {
            return ++walletsCalls <= 1 ? QString()
                                       : QStringLiteral("{\"ok\":true,\"wallets\":[{\"name\":\"w\",\"network\":\"testnet\"}]}");
        };
        int serversCalls = 0;
        wallet().answers["servers"] = [&serversCalls](const QVariantList &) {
            return ++serversCalls <= 1 ? QString() : QStringLiteral("{\"ok\":true,\"servers\":[]}");
        };
        int statusCalls = 0;
        wallet().answers["wallet_status"] = [&statusCalls](const QVariantList &) {
            return ++statusCalls <= 1 ? QString() : QStringLiteral("{\"ok\":true,\"open\":false}");
        };
        start();
        QVERIFY(!b->walletsKnown());
        QVERIFY(b->lastError().contains("wallets: "));
        QVERIFY(b->lastError().contains("status: "));
        QVERIFY(b->lastError().contains("servers: "));
        QTRY_VERIFY_WITH_TIMEOUT(b->walletsKnown(), 5000);
        QVERIFY(!b->serversJson().isEmpty());
        QVERIFY(b->walletsJson().contains("\"w\""));
        QCOMPARE(parse(b->networksJson()).value("active").toString(), QStringLiteral("testnet"));
        QVERIFY2(!b->lastError().contains("wallets: ") && !b->lastError().contains("networks: ")
                     && !b->lastError().contains("status: ") && !b->lastError().contains("servers: "),
                 qPrintable(b->lastError()));
    }

    // Once read, the list stays: a later refused read keeps it on screen.
    void aWalletListReadOnceSurvivesARefusedRead() {
        wallet().answer("list_wallets", "{\"ok\":true,\"wallets\":[{\"name\":\"w\",\"network\":\"testnet\"}]}");
        start();
        QVERIFY(b->walletsKnown());
        wallet().answer("list_wallets", QString());
        b->refresh();
        QVERIFY(b->walletsKnown());
        QVERIFY(b->walletsJson().contains("\"w\""));
    }
};

QTEST_GUILESS_MAIN(BackendTest)
#include "backend_test.moc"
