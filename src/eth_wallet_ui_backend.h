#pragma once

#include <functional>

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTimer>

#include "eth_wallet_ui_apply.h"
#include "eth_wallet_ui_asks.h"
#include "eth_wallet_ui_guard.h"
#include "eth_wallet_ui_intent.h"
#include "eth_wallet_ui_scope.h"
#include "rep_eth_wallet_ui_source.h"
#include "logos_module_context.h"

// The Ethereum wallet UI backend.
//
// Every backend call is made here over the generated typed client; the QML half renders and
// makes no module calls of its own. Nothing on this class takes or returns key material: it
// requests signatures and reads which accounts exist, and that is the whole of its reach.
//
// It holds no rule about what may reach the screen. Every scoped value is produced by a pure
// transition in eth_wallet_ui_apply.h and published through publishScope() below, so the guard
// deciding whether a reply is rendered is executed by doctests/test_apply.cpp rather than
// described by a grep over this file.
class EthWalletUiBackend : public EthWalletUiSimpleSource,
                           public LogosModuleContext
{
public:
    EthWalletUiBackend();

    void refresh() override;
    void refreshAccounts() override;
    bool saveContact(QString address, QString name) override;
    void forgetContact(QString address) override;
    void selectAccount(QString address) override;
    void selectChain(int chainId) override;
    void quote(QString requestJson) override;
    void setQuoteAutoRefresh(bool on) override;
    void submitSend(QString requestJson) override;
    void pollSend() override;
    void cancelSend() override;
    void refreshTxStatus(QString hashHex) override;
    void resendBlockedNonce(int chainId) override;
    void dismissResend() override;
    void fetchTxDetails(QString hashHex) override;
    void refreshVerifiedProxy() override;
    void refreshPending() override;
    void chooseTokenSort(QString order) override;
    void acceptIntentSend(QString requestId) override;
    void declineIntentSend(QString requestId) override;
    void askManageAccounts() override;
    void askConfigureRpc() override;
    void askOperateVerifiedRouting() override;
    void askConfigureTokenLists() override;
    void askUnlockWallets(QString paramsJson) override;

    /// The two halves of the selection, overridden onto publishSelection() below. Overriding
    /// rather than shadowing is what makes the withdrawal unavoidable: a handler that
    /// publishes an account or a network gets it whether it asked for it or not.
    void setSelectedAccount(QString address) override;
    void setActiveNetworkJson(QString networkJson) override;

    /// intents_module's delivery, through the generated glue, which takes it from
    /// intents_module only. `evm.transactions.send` is put up for review, and answered once the
    /// human declines it, its send settles or its deadline passes.
    QString deliver(const QString &dispatch, const QString &intent, const QString &paramsJson,
                    const QString &requester);

protected:
    void onContextReady() override;

private:
    /// The ONE place the selection moves. Withdraws every value the new selection does not
    /// describe, bumps the generation so an in-flight reply for the old one is dropped, and
    /// only then publishes the selection — the other order shows the previous account's
    /// figures under the new name.
    void publishSelection(const QString &account, const QString &networkJson);
    ScopedState scopeSnapshot() const;
    /// The ONLY writer of a scoped property. Everything on screen that means something against
    /// a particular account and network reaches the view through here.
    void publishScope(const ScopedState &s);

    /// The account and network on screen right now: what every reply is checked against.
    Selection shown() const;

    /// Whether the selection has stood still since `gen` was taken. Every synchronous read
    /// spins the event loop, so an answer in hand can already be older than the screen.
    bool selectionHeld(quint64 gen) const { return gen == m_dataGen; }

    /// Move this view's local Send chain cursor to a currently in-scope record.
    bool adoptChain(int chainId);

    /// Enter a guarded async lane: raise its spinner and arm the lapse timer that hands the
    /// guard on when a callback never fires. Both lanes go through here, so neither can be
    /// written with a spinner nobody lowers or a re-run nobody drains.
    bool beginLane(AsyncLane &lane, quint64 *slot);
    /// Hand the guard on: run the re-run queued behind this claim, or take the spinner down.
    void handOnLane(AsyncLane &lane);
    /// Take a bare claim and raise the spinner it drives, arming the lapse that lowers it when
    /// the callback never fires. `InFlight` expires by itself; a published spinner does not, so
    /// one without the other is a spinner nobody takes down. No queue: this covers a claim a
    /// BUTTON takes, and the button is disabled while it is held.
    bool beginClaim(InFlight &claim, quint64 *slot, const SetLoading &setLoading, int legs = 1,
                    int callMs = kCallBudgetMs);

    void loadNetwork();
    void loadAccounts();
    /// Read balances then history, asynchronously. Both legs reach eth_rpc's verified gate,
    /// which spends a probe budget before answering — on the GUI thread that is a freeze.
    void loadBalancesAndHistory();
    void loadFeeTiers();

    /// One quote, priced asynchronously.
    void runQuote(const QString &requestJson, bool interactive);

    /// The resend's second and third legs: price it past the floor, then quote it for review.
    void priceResend(const QJsonObject &blocked, quint64 slot, quint64 gen);
    void quoteResend(const QJsonObject &request, quint64 slot, quint64 gen);
    void endResend(quint64 slot, const QString &error = QString());

    /// Take the order a listing reply rode back on. list_tokens and get_balances both carry
    /// it, so the persisted order reaches the view on whichever lands first. `issuedAt` is
    /// the choice counter the read went out under; see m_sortChoiceGen.
    void adoptTokenSort(const QString &reply, quint64 issuedAt);

    void applyBalancesReply(const QString &reply);
    void applyHistoryReply(const QString &reply);

    /// Start or stop the receipt sweep, and publish which it is. `start()` on a running
    /// timer restarts its interval, so re-arming is deliberately a no-op.
    void setSweep(bool due);

    /// Publish the verified-proxy verdict, and poll it unless verification is confirmed off.
    void applyVerifiedProxy(const QString &verdictJson);

    /// One tick of the verdict poll: probe, or count the tick that could not ask.
    void pollVerifiedProxy();

    /// Surface a backend refusal verbatim on the wallet's own error line.
    bool failed(const QString &reply, const QString &context);

    /// Check a delivered request and, when it passes, put it up for review and price it.
    void openIntentReview(const QString &requestJson, const QString &dispatch);
    /// Price the review on screen, unless it is priced or a pricing is under way (that one
    /// prices the current review again as it lands, if the review moved on).
    void priceIntentReview();
    /// The review on screen leaves it: answered `error` with `data`, unless that is empty.
    void endIntentReview(const QString &dispatch, const QString &error, const QJsonObject &data);
    /// The deadline for `dispatch`: intents_module's backstop less a margin.
    void deliveryDeadlinePassed(const QString &dispatch);

    using Publish = std::function<void(const QJsonObject &state)>;
    /// Ask intents_module for `intent` as `ask`'s newest request, publishing each step; a
    /// request it replaces is withdrawn. The answer comes as `settled` fires (onContextReady).
    void askThrough(IntentAsk &ask, const QString &intent, const QJsonObject &params,
                    const QJsonObject &opened, const Publish &publish);
    void fetchIntentResult(IntentAsk &ask, const QString &handle, const Publish &publish);
    void withdraw(const IntentAsk::Open &open);
    void askHandoff(const QString &intent);
    /// The send waiting on a human, and the signer asked to look at it: every change of the
    /// approval handle goes through here.
    void setApprovalHandle(const QString &handle);
    void publishApprovalAsk(const QJsonObject &state);
    /// Answer a delivery of intents_module's, once, in the codes it passes on (intentsModuleError).
    /// Empty `dispatch`: none waiting.
    void respondIntent(const QString &dispatch, bool ok, const QJsonObject &data, const QString &error);
    /// The pending send settled: the delivery waiting on it hears how.
    void answerSettledDelivery(const QString &requestId);
    /// intents_module started over: its requests and deliveries went with it.
    void intentsRestarted();

    /// Re-enter on a clean event-loop stack. Required from event callbacks: calling out
    /// synchronously from an IPC callback blocks the thread that would deliver the reply.
    void refreshSoon();
    void loadContacts();

    bool m_inFlight = false;
    /// One outstanding re-read of a network that could not be read. Withdrawing the chain
    /// leaves the wallet showing dashes, so something has to ask again — but only ever one.
    bool m_networkRetry = false;
    /// A refresh asked for while one was running. Queued rather than dropped: the reads spin
    /// the event loop, so a chain change landing mid-refresh would never be read at all.
    bool m_refreshAgain = false;
    /// Bumped when eth_rpc announces a registry change. list_networks is synchronous and may
    /// dispatch that event inside its own nested loop; an older snapshot must not be published.
    quint64 m_registryGen = 0;
    /// Polls a pending send until it settles. Stopped once nothing is in flight.
    QTimer m_sendPoll;
    QTimer m_accountsPoll;
    InFlight m_accountsRead;
    /// Sweeps broadcast transactions for receipts. Runs only while a row is pending.
    QTimer m_pendingPoll;
    /// Re-reads the verified-proxy verdict. Stopped only on a confirmed "off" mode.
    QTimer m_vpPoll;
    /// One probe at a time: the async read can outlast the poll interval. No queue and no
    /// spinner, so it is a bare claim rather than a lane.
    InFlight m_vpInFlight;
    /// Verdict polls in a row that learned nothing. Bounded, so a backend that has gone
    /// quiet cannot leave its last "ready" verdict on screen indefinitely.
    int m_vpSilent = 0;

    /// One balances+history read at a time, with exactly one re-read queued behind it.
    AsyncLane m_dataLane;
    /// One sweep at a time — it costs a probe plus a receipt RPC per due row.
    InFlight m_pendingInFlight;
    /// One transaction-details fetch at a time. A bare claim rather than a lane: a second press
    /// of the button should be ignored, not queued behind the first.
    InFlight m_detailsInFlight;
    /// One receipt re-read at a time, on the same terms as the fetch above.
    InFlight m_txStatusInFlight;
    /// One resend at a time, across its receipt check, fee read and quote.
    InFlight m_resendInFlight;
    /// One quote at a time, with exactly one re-price coalesced behind it: a keystroke
    /// arriving mid-call must still be priced, but every keystroke must not be a round-trip.
    AsyncLane m_quoteLane;
    InFlight m_feesInFlight;
    /// One acceptance of another app's request at a time: a bare claim, because the dialog's
    /// buttons are disabled while it is held. Its pricing is one at a time too (m_intentPricing).
    InFlight m_intentSendInFlight;
    /// Which intents_module delivery the review on screen and the pending send answer.
    IntentDeliveries m_deliveries;
    /// When each open delivery was taken, for its deadline.
    QHash<QString, QElapsedTimer> m_deliveredAt;
    /// The request id the pricing under way is for.
    QString m_intentPricing;
    IntentAsk m_handoffAsk;
    IntentAsk m_unlockAsk;
    IntentAsk m_approvalAsk;
    /// Whether anything queued behind the live quote was a user edit. Carried separately, or a
    /// keystroke arriving behind a timer tick replays as a tick and its refusal is swallowed.
    bool m_quoteAgainInteractive = false;
    /// The newest request seen; what the timer re-sends. Cleared when the dialog closes, so
    /// a tick can never re-price a request the user has walked away from.
    QString m_quoteRequest;
    /// Ask #4's periodic re-price. Runs only while the Send dialog is open.
    QTimer m_quotePoll;
    /// Bumped whenever the account or chain changes, so a reply for the previous one is
    /// dropped. Half the guard only: it knows about moves this view MADE, and is blind to a
    /// move it has not observed — `answersFor` checks the scope the reply itself names.
    quint64 m_dataGen = 0;
    /// The same, one dimension narrower: bumped when the REQUEST changes, so a reply priced
    /// for the previous token, tier or amount cannot land under the new one.
    quint64 m_quoteGen = 0;
    /// Bumped by every token-order CHOICE. Three different reads echo the persisted order, and
    /// one of them may already be in flight when the user picks a different one: its reply
    /// names the order it was replaced by. Compared against the counter each read captured.
    quint64 m_sortChoiceGen = 0;
};
