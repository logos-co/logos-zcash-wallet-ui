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
};

QTEST_GUILESS_MAIN(BackendTest)
#include "backend_test.moc"
