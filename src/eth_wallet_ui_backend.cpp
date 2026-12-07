#include "eth_wallet_ui_backend.h"

#include <QDateTime>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

// The generated umbrella carrying `struct LogosModules` — without it `modules()` is an
// incomplete type and every dependency call fails to compile.
#include "logos_sdk.h"

namespace {

constexpr int kSendPollMs = 1500;
constexpr int kPendingPollMs = 5000;
constexpr int kAccountsPollMs = 15000;
// eth_rpc's verdict TTL is also 5s, so a tick typically MISSES that cache and pays a real
// probe. Every poll below is asynchronous for exactly that reason.
constexpr int kVerifiedPollMs = 5000;
// Verdict polls that learned nothing tolerated (~15s) before the published verdict is
// withdrawn. One transport blip must not repaint the chip; a backend that has stopped
// answering must not leave a stale "ready" on screen while nothing is being verified.
constexpr int kMaxSilentPolls = 3;
// Ask #4's refresh. Twelve seconds is one mainnet block: the base fee moves at most 12.5% per
// block, so a faster poll cannot learn anything new. It also clears eth_rpc's 5s verdict TTL
// above, so a tick does not collide with the verified-proxy probe.
constexpr int kQuotePollMs = 12000;
const QString kIntentsModule = QStringLiteral("intents_module");
constexpr int kIntentsCallMs = 10000;
} // namespace

// Wired here rather than in onContextReady: a lane entered before its spinner and its re-run
// were attached would raise a spinner nothing lowers.
EthWalletUiBackend::EthWalletUiBackend()
{
    m_dataLane.budgetMs = kTwoCallBudgetMs;
    m_dataLane.setLoading = [this](bool on) {
        setDataLoading(on);
        // A lane going down without the balances reply having landed means that reply was
        // lost. A spinner is not an answer, so the leg comes down with it.
        if (!on)
            setBalancesLoading(false);
    };
    m_dataLane.rerun = [this] { loadBalancesAndHistory(); };

    m_quoteLane.budgetMs = kOneSendCallBudgetMs;
    m_quoteLane.setLoading = [this](bool on) { setQuoteLoading(on); };
    m_quoteLane.rerun = [this] {
        const bool wasEdit = m_quoteAgainInteractive;
        m_quoteAgainInteractive = false;
        runQuote(m_quoteRequest, wasEdit);
    };

}

bool EthWalletUiBackend::failed(const QString &reply, const QString &context)
{
    if (replyOk(reply))
        return false;
    setLastError(refusal(reply, context));
    return true;
}

Selection EthWalletUiBackend::shown() const
{
    return selectionOf(selectedAccount(), activeNetworkJson());
}

// Assigned by name, not positionally: every field here is a QString or a bool, so a snapshot
// that fell out of step with the struct would compile and publish the wrong value.
ScopedState EthWalletUiBackend::scopeSnapshot() const
{
    ScopedState s;
    s.at = shown();
    s.fresh = scopedDataFresh();
    s.balances = balancesJson();
    s.balancesRoute = balancesRoute();
    s.history = historyJson();
    s.blockedChains = blockedChainsJson();
    s.blockedNonces = blockedNoncesJson();
    s.resendReview = resendReviewJson();
    s.quote = quoteJson();
    s.quoteRequest = quoteRequestJson();
    s.quoteStale = quoteStale();
    s.sendError = sendError();
    s.txDetails = txDetailsJson();
    s.tokens = tokensJson();
    s.feeTiers = feeTiersJson();
    s.verifiedProxy = verifiedProxyJson();
    return s;
}

// The generated setters are change-guarded, so publishing a whole snapshot moves only what a
// transition actually touched.
void EthWalletUiBackend::publishScope(const ScopedState &s)
{
    setScopedDataFresh(s.fresh);
    setBalancesJson(s.balances);
    setBalancesRoute(s.balancesRoute);
    setHistoryJson(s.history);
    setBlockedChainsJson(s.blockedChains);
    setBlockedNoncesJson(s.blockedNonces);
    setResendReviewJson(s.resendReview);
    setQuoteJson(s.quote);
    setQuoteRequestJson(s.quoteRequest);
    setQuoteStale(s.quoteStale);
    setSendError(s.sendError);
    setTxDetailsJson(s.txDetails);
    setTokensJson(s.tokens);
    setFeeTiersJson(s.feeTiers);
    setVerifiedProxyJson(s.verifiedProxy);
}

void EthWalletUiBackend::publishSelection(const QString &account, const QString &networkJson)
{
    ScopedState s = scopeSnapshot();
    const Selection to = selectionOf(account, networkJson);
    const bool chainMoved = s.at.chainId != to.chainId;
    if (enterScope(s, to)) {
        // Withdraw BEFORE publishing the selection below: the two reach the view as separate
        // updates, and the other order puts the previous account's figures under the new name.
        ++m_dataGen;
        ++m_quoteGen;
        publishScope(s);
    }
    // The staleness bound counts silence about the chain on screen, so a new chain starts it
    // again rather than inheriting the last one's unanswered ticks.
    if (chainMoved)
        m_vpSilent = 0;
    EthWalletUiSimpleSource::setSelectedAccount(account);
    EthWalletUiSimpleSource::setActiveNetworkJson(networkJson);
}

bool EthWalletUiBackend::adoptChain(int chainId)
{
    if (chainId == shown().chainId)
        return false;
    // list_networks is not chain-scoped, so the new network's own object is already in hand.
    // Without it the chip would read "—" for the frames before the refresh below lands.
    const QJsonArray all = QJsonDocument::fromJson(networksJson().toUtf8()).array();
    for (const QJsonValue &v : all) {
        const QJsonObject n = v.toObject();
        if (n.value(QStringLiteral("chainId")).toInt() == chainId) {
            setActiveNetworkJson(
                QString::fromUtf8(QJsonDocument(n).toJson(QJsonDocument::Compact)));
            return true;
        }
    }
    setActiveNetworkJson(QStringLiteral("{\"chainId\":%1}").arg(chainId));
    return true;
}

bool EthWalletUiBackend::beginLane(AsyncLane &lane, quint64 *slot)
{
    if (!takeLane(lane, slot))
        return false;
    lane.setLoading(true);
    // The claim is a DEADLINE and a callback can simply never fire. Without this the re-run
    // queued behind a lost call is stranded and the spinner never comes down.
    QTimer::singleShot(lane.budgetMs + 1, this, [this, &lane] {
        if (!lane.busy())
            handOnLane(lane);
    });
    return true;
}

void EthWalletUiBackend::handOnLane(AsyncLane &lane)
{
    if (laneFinish(lane) == LaneStep::Rerun)
        lane.rerun();
    else
        lane.setLoading(false);
}

bool EthWalletUiBackend::beginClaim(InFlight &claim, quint64 *slot, const SetLoading &setLoading,
                                    int legs, int callMs)
{
    const int budgetMs = guardBudgetMs(legs, callMs);
    if (!claim.take(budgetMs, slot))
        return false;
    setLoading(true);
    // The claim is a DEADLINE and a callback can simply never fire. Without this the spinner
    // outlives the call it is about and the button never comes back.
    QTimer::singleShot(budgetMs + 1, this, [this, &claim, setLoading] {
        if (!claim.busy())
            setLoading(false);
    });
    return true;
}

void EthWalletUiBackend::setSelectedAccount(QString address)
{
    publishSelection(address, activeNetworkJson());
}

void EthWalletUiBackend::setActiveNetworkJson(QString networkJson)
{
    publishSelection(selectedAccount(), networkJson);
}

void EthWalletUiBackend::refreshSoon()
{
    QTimer::singleShot(0, [this] { refresh(); });
}

void EthWalletUiBackend::applyVerifiedProxy(const QString &verdictJson)
{
    ScopedState s = scopeSnapshot();
    const VerdictApplied v = applyVerdict(s, verdictJson, m_vpSilent, kMaxSilentPolls);
    m_vpSilent = v.silent;
    publishScope(s);
    if (!v.poll)
        m_vpPoll.stop();
    else if (!m_vpPoll.isActive())
        m_vpPoll.start();
}

void EthWalletUiBackend::onContextReady()
{
    // A signer loaded after this view may already hold accounts without emitting a change.
    // Re-read periodically so discovery does not depend on the order apps were opened.
    m_accountsPoll.setInterval(kAccountsPollMs);
    QObject::connect(&m_accountsPoll, &QTimer::timeout, this, [this] { refreshAccounts(); });
    m_accountsPoll.start();
    m_sendPoll.setInterval(kSendPollMs);
    QObject::connect(&m_sendPoll, &QTimer::timeout, [this] { pollSend(); });
    m_pendingPoll.setInterval(kPendingPollMs);
    QObject::connect(&m_pendingPoll, &QTimer::timeout, [this] { refreshPending(); });
    m_vpPoll.setInterval(kVerifiedPollMs);
    QObject::connect(&m_vpPoll, &QTimer::timeout, [this] { pollVerifiedProxy(); });
    m_quotePoll.setInterval(kQuotePollMs);
    QObject::connect(&m_quotePoll, &QTimer::timeout, [this] {
        // A send awaiting a human is settled, not being priced: re-quoting it would move the
        // figures out from under the transaction already sitting in the signer.
        if (m_quoteRequest.isEmpty() || !pendingRequestId().isEmpty())
            return;
        runQuote(m_quoteRequest, false);
    });

    // Balances move without us asking — a send from elsewhere, a block landing. Subscribing
    // makes that a push; the send poll below is the only thing that needs a timer.
    //
    // The event names the account. It does NOT name a chain, so this is half a scope check:
    // a move on a chain we are not showing still costs one re-read.
    modules().eth_wallet_backend.onBalances_updated([this](QString address) {
        if (address.isEmpty() || address.compare(selectedAccount(), Qt::CaseInsensitive) == 0)
            refreshSoon();
    });
    modules().eth_wallet_backend.onSend_status_changed([this](QString) {
        QTimer::singleShot(0, [this] { pollSend(); });
    });
    // A settled receipt moves balances and one history row, not the network or the accounts.
    // The event names a HASH and no scope, so it cannot be filtered — the re-read it triggers
    // is checked against the selection on screen by the appliers instead.
    modules().eth_wallet_backend.onTx_status_changed([this](QString) {
        QTimer::singleShot(0, [this] { loadBalancesAndHistory(); });
    });
    // The keystore is mutated from another app entirely, so the roster and the NAMES on it
    // move without this view doing anything. The count in the payload is advisory — a rename
    // does not move it — so it is discarded and the whole selection is re-read.
    modules().eth_wallet_backend.onAccounts_changed([this](int) { refreshSoon(); });
    // The set of tokens OFFERED on a chain moves without this view asking. Token Lists owns
    // membership; Wallet only refreshes its multi-chain portfolio when that shared state moves.
    modules().eth_wallet_backend.onTokens_changed([this](int chainId) {
        Q_UNUSED(chainId);
        refreshSoon();
    });
    // Device-wide and chainless. The rows are BUILT in this order, so adopting it is what
    // makes an order chosen in another wallet instance visible here.
    modules().eth_wallet_backend.onToken_sort_changed([this](QString order) {
        setTokenSort(order);
        refreshSoon();
    });
    // eth_rpc's record for a chain moved, and eth_rpc is configured from ANOTHER app. This is
    // what restores the verdict: `applyVerdict` stops the poll on a confirmed `off`, so
    // without this, verification switched on elsewhere would never reach this screen. The
    // refresh carries the verdict inline and restarts the poll, so nothing else is needed.
    modules().eth_wallet_backend.onNetworks_changed([this](int) {
        ++m_registryGen;
        refreshSoon();
    });

    refresh();
    // A request of this wallet's was answered: pull the answer, on a clean stack.
    modules().bind_intents(kIntentsModule).onSettled([this](const QString &handle) {
        QTimer::singleShot(0, this, [this, handle] {
            if (handle == m_handoffAsk.handle)
                fetchIntentResult(m_handoffAsk, handle,
                                  [this](const QJsonObject &s) { setHandoffJson(toJsonCompact(s)); });
            else if (handle == m_unlockAsk.handle)
                fetchIntentResult(m_unlockAsk, handle, [this](const QJsonObject &s) {
                    setUnlockJson(toJsonCompact(s));
                    if (s.value(QStringLiteral("state")).toString() == QLatin1String("ok"))
                        refreshAccounts();
                });
            else if (handle == m_approvalAsk.handle)
                fetchIntentResult(m_approvalAsk, handle,
                                  [this](const QJsonObject &s) { publishApprovalAsk(s); });
        });
    });
    // Armed again: intents_module started over, and nothing it held settles.
    modules().bind_intents(kIntentsModule).onSubscriptionStatus([this](logos::SubStatus status, std::uint64_t generation) {
        if (status == logos::SubStatus::Armed && generation > 1)
            QTimer::singleShot(0, this, [this] { intentsRestarted(); });
    });
}

void EthWalletUiBackend::loadNetwork()
{
    const quint64 registryGen = m_registryGen;
    const QString all = modules().eth_wallet_backend.list_networks();
    if (registryGen != m_registryGen) {
        m_refreshAgain = true;
        return;
    }
    if (failed(all, QStringLiteral("networks"))) {
        setNetworksJson(QStringLiteral("[]"));
        setActiveNetworkJson(QStringLiteral("{}"));
        return;
    }
    const QJsonObject registry = parseObject(all);
    const QJsonArray networks = registry.value(QStringLiteral("networks")).toArray();
    setNetworksJson(QString::fromUtf8(QJsonDocument(networks).toJson(QJsonDocument::Compact)));
    setNetworkScope(registry.value(QStringLiteral("scope")).toString(QStringLiteral("mainnets")));
    const int chosen = chooseChain(networks, shown().chainId);
    if (chosen == 0)
        setActiveNetworkJson(QStringLiteral("{}"));
    else if (adoptChain(chosen))
        m_refreshAgain = true;

    // Compose every enabled in-scope chain's offered rows. The local cursor is irrelevant to
    // this view; it is used only by Send.
    const quint64 sortGen = m_sortChoiceGen;
    QJsonArray tokens;
    QString sortReply;
    for (const QJsonValue &networkValue : networks) {
        const QJsonObject network = networkValue.toObject();
        const int chainId = network.value(QStringLiteral("chainId")).toInt();
        const QString reply = modules().eth_wallet_backend.list_tokens(chainId);
        if (!replyOk(reply)) {
            setLastError(refusal(reply, QStringLiteral("tokens")));
            continue;
        }
        sortReply = reply;
        for (const QJsonValue &tokenValue : parseObject(reply).value(QStringLiteral("tokens")).toArray()) {
            QJsonObject token = tokenValue.toObject();
            token.insert(QStringLiteral("chainId"), chainId);
            token.insert(QStringLiteral("network"), network.value(QStringLiteral("name")));
            token.insert(QStringLiteral("testnet"), network.value(QStringLiteral("testnet")));
            tokens.append(token);
        }
    }
    ScopedState s = scopeSnapshot();
    s.tokens = QString::fromUtf8(QJsonDocument(tokens).toJson(QJsonDocument::Compact));
    publishScope(s);
    adoptTokenSort(sortReply, sortGen);
}

void EthWalletUiBackend::loadAccounts()
{
    // BOTH reads before EITHER write: each is a synchronous call that spins the event loop, so
    // a roster published between them is on screen under the names it had before — and an
    // account that just left the keystore is on screen with nothing selected beside it.
    const QString reply = modules().eth_wallet_backend.list_accounts();
    const QString labels = modules().eth_wallet_backend.get_account_labels();
    const QString wallets = modules().eth_wallet_backend.get_account_wallets();
    const QString roster = modules().eth_wallet_backend.account_roster();
    const QString signerWallets = modules().eth_wallet_backend.signer_wallets();
    if (failed(reply, QStringLiteral("accounts")))
        return;
    setAccountsJson(member(reply, "accounts"));

    // A failed read KEEPS the previous names rather than blanking the picker: a missing name
    // is cosmetic, and flickering an account's identity is worse than showing a stale one.
    if (replyOk(labels))
        setAccountLabelsJson(member(labels, "labels"));
    // Same rule as the names above: a failed read keeps what was on screen. A picker that
    // drops back to bare addresses for one refresh is a picker whose rows change identity.
    if (replyOk(wallets))
        setAccountWalletsJson(member(wallets, "wallets"));
    // Same again: the picker keeps the signers it showed rather than drop to bare addresses.
    if (replyOk(roster))
        setAccountRosterJson(member(roster, "accounts"));
    if (replyOk(signerWallets))
        setSignerWalletsJson(member(signerWallets, "wallets"));
    // The address book is neither scoped to an account nor to a chain, so it is read here
    // with the roster rather than in loadBalancesAndHistory: it does not change when either
    // moves, and re-reading it there would cost a call per selection.
    loadContacts();

    const QJsonArray list = QJsonDocument::fromJson(accountsJson().toUtf8()).array();
    const bool stillThere = std::any_of(list.begin(), list.end(), [this](const QJsonValue &v) {
        return v.toString().compare(selectedAccount(), Qt::CaseInsensitive) == 0;
    });
    // setSelectedAccount IS the withdrawal: an account that disappeared from the keystore
    // moves the scope exactly as a click on the picker does.
    if (!stillThere)
        setSelectedAccount(list.isEmpty() ? QString() : list.first().toString());
}

void EthWalletUiBackend::refreshAccounts()
{
    if (m_inFlight)
        return;
    quint64 slot = 0;
    if (!m_accountsRead.take(kOneCallBudgetMs, &slot))
        return;
    modules().eth_wallet_backend.list_accountsAsyncResult(
        [this, slot](logos::AsyncResult<QString> result) {
            if (!m_accountsRead.isCurrent(slot))
                return;
            const bool timely = m_accountsRead.busy();
            m_accountsRead.release(slot);
            // Discovery is a background hint. Failed reads never erase the current roster.
            if (!timely || !result.ok() || !replyOk(result.value))
                return;
            if (member(result.value, "accounts") != accountsJson())
                refreshSoon(); // Read names/origins together and preserve the selection.
        }, Timeout(kCallBudgetMs));
}

void EthWalletUiBackend::loadBalancesAndHistory()
{
    if (selectedAccount().isEmpty()) {
        ScopedState s = scopeSnapshot();
        applyNoAccount(s);
        publishScope(s);
        setSweep(false);
        setDataLoading(false);
        setBalancesLoading(false);
        return;
    }
    quint64 slot = 0;
    if (!beginLane(m_dataLane, &slot))
        return;
    setBalancesLoading(true);

    const quint64 gen = m_dataGen;
    const quint64 sortGen = m_sortChoiceGen;
    const QString who = selectedAccount();
    // AsyncResult, not Async: the plain variant hands back a bare QString, so a failed call
    // is indistinguishable from a reply, and a call refused synchronously never calls back.
    modules().eth_wallet_backend.get_balancesAsyncResult(who,
        [this, gen, sortGen, who, slot](logos::AsyncResult<QString> bal) {
            if (!m_dataLane.owns(slot))
                return;
            // Unconditionally, and ahead of the generation check: a reply for a superseded
            // selection still finishes this leg, and the history call goes out next.
            setBalancesLoading(false);
            if (gen == m_dataGen) {
                const QJsonArray networks = QJsonDocument::fromJson(networksJson().toUtf8()).array();
                const QString reply = bal.ok()
                    ? flattenBalances(bal.value, networks, shown().chainId) : QString();
                // Not scope-gated: the order is one persisted setting, not a chain-scoped one,
                // so a reply for another selection still names the order that was chosen.
                adoptTokenSort(reply, sortGen);
                applyBalancesReply(reply);
            }
            modules().eth_wallet_backend.get_historyAsyncResult(who,
                [this, gen, slot](logos::AsyncResult<QString> hist) {
                    m_dataLane.release(slot);
                    if (!m_dataLane.owns(slot))
                        return;
                    if (gen == m_dataGen) {
                        const QString reply = hist.ok()
                            ? scopeComposerHistory(hist.value, shown().chainId) : QString();
                        applyHistoryReply(reply);
                    }
                    handOnLane(m_dataLane);
                },
                Timeout(kCallBudgetMs));
        },
        Timeout(kCallBudgetMs));
}

void EthWalletUiBackend::applyBalancesReply(const QString &reply)
{
    ScopedState s = scopeSnapshot();
    const Applied a = applyBalances(s, reply);
    publishScope(s);
    if (!a.error.isEmpty())
        setLastError(a.error);
}

void EthWalletUiBackend::applyHistoryReply(const QString &reply)
{
    ScopedState s = scopeSnapshot();
    const HistoryApplied h = applyHistory(s, reply, QDateTime::currentSecsSinceEpoch());
    if (h.sweep != SweepVerdict::Unchanged)
        setSweep(h.sweep == SweepVerdict::Run);
    publishScope(s);
}

void EthWalletUiBackend::setSweep(bool due)
{
    if (!due)
        m_pendingPoll.stop();
    else if (!m_pendingPoll.isActive())
        m_pendingPoll.start();
    setSweepingReceipts(due);
}

void EthWalletUiBackend::loadFeeTiers()
{
    // ASYNC, and on its own claim rather than the data lane: this is a second cold handshake
    // to the same node, in flight beside the balances read and unable to share its connection.
    // Run last in every refresh() and synchronous, it froze the GUI thread for the backend's
    // whole fees allowance. Not moved to the Send dialog's open path instead — that would
    // relocate the same freeze onto a click.
    quint64 slot = 0;
    if (!beginClaim(m_feesInFlight, &slot, [this](bool on) { setFeeTiersLoading(on); }, 1, kSendCallBudgetMs))
        return;
    const quint64 gen = m_dataGen;
    if (shown().chainId == 0) {
        m_feesInFlight.release(slot);
        setFeeTiersLoading(false);
        return;
    }
    modules().eth_wallet_backend.suggest_feesAsyncResult(shown().chainId,
        [this, gen, slot](logos::AsyncResult<QString> res) {
            m_feesInFlight.release(slot);
            if (!m_feesInFlight.isCurrent(slot) || gen != m_dataGen)
                return;
            ScopedState s = scopeSnapshot();
            applyFeeTiers(s, res.ok() ? res.value : QString());
            publishScope(s);
            setFeeTiersLoading(false);
        },
        Timeout(kSendCallBudgetMs));
}

void EthWalletUiBackend::refresh()
{
    // Queued, not dropped: the synchronous reads below spin the event loop, so a chain change
    // arriving mid-refresh would otherwise never be read and the view would keep the previous
    // network's data with the backend already on the new one.
    if (m_inFlight) {
        m_refreshAgain = true;
        return;
    }
    m_inFlight = true;
    setLastError(QString());

    loadNetwork();
    loadAccounts();
    loadBalancesAndHistory();
    loadFeeTiers();
    refreshVerifiedProxy();

    m_inFlight = false;
    if (m_refreshAgain) {
        m_refreshAgain = false;
        refreshSoon();
    }
}

void EthWalletUiBackend::selectAccount(QString address)
{
    // The setter IS the withdrawal — see publishSelection().
    setSelectedAccount(address);
    loadBalancesAndHistory();
}

void EthWalletUiBackend::selectChain(int chainId)
{
    setLastError(QString());
    if (!adoptChain(chainId))
        return;
    // This cursor is local: a pending send keeps its own chain and never holds this picker.
    refresh();
}

void EthWalletUiBackend::quote(QString requestJson)
{
    runQuote(requestJson, true);
}

void EthWalletUiBackend::runQuote(const QString &requestJson, bool interactive)
{
    if (requestJson != m_quoteRequest)
        ++m_quoteGen;
    m_quoteRequest = requestJson;
    // Hooked on the REQUEST, not on whether anything below calls: what is published priced the
    // previous token, tier or amount, which makes it the WRONG number under this form rather
    // than a stale one. A form that describes no send withdraws exactly like any other change.
    ScopedState s = scopeSnapshot();
    enterQuoteRequest(s, requestJson);
    // Before the return below, not after: the refusal was worded for the request the user has
    // just edited away, and a form that describes no send cannot be the one it is about.
    if (interactive)
        s.sendError.clear();
    publishScope(s);
    if (!describesASend(requestJson)) {
        setQuoteLoading(false);
        return;
    }

    // ASYNC deliberately: prepare_send reaches eth_rpc's verified gate, fee_module, a balance
    // read and a nonce read, and QML calls this on every keystroke. Synchronously that is a
    // freeze.
    quint64 slot = 0;
    if (!beginLane(m_quoteLane, &slot)) {
        m_quoteAgainInteractive = m_quoteAgainInteractive || interactive;
        return;
    }
    const quint64 gen = m_dataGen;
    const quint64 qgen = m_quoteGen;
    const QString priced = requestJson;
    modules().eth_wallet_backend.prepare_sendAsyncResult(requestJson,
        [this, gen, qgen, slot, priced, interactive](logos::AsyncResult<QString> res) {
            m_quoteLane.release(slot);
            if (!m_quoteLane.owns(slot))
                return;
            if (gen == m_dataGen && qgen == m_quoteGen) {
                ScopedState st = scopeSnapshot();
                applyQuote(st, res.ok() ? res.value : QString(), priced, interactive);
                publishScope(st);
            }
            handOnLane(m_quoteLane);
        },
        Timeout(kSendCallBudgetMs));
}

void EthWalletUiBackend::setQuoteAutoRefresh(bool on)
{
    ScopedState s = scopeSnapshot();
    if (!on) {
        m_quotePoll.stop();
        // Forget the request AND the figures it priced: with the dialog closed the quote
        // describes nothing on screen, and a reply still in flight must not repopulate it.
        ++m_quoteGen;
        m_quoteRequest.clear();
        withdrawQuote(s);
        publishScope(s);
        return;
    }
    s.sendError.clear();
    publishScope(s);
    if (!m_quotePoll.isActive())
        m_quotePoll.start();
}

void EthWalletUiBackend::submitSend(QString requestJson)
{
    ScopedState s = scopeSnapshot();
    s.sendError.clear();
    publishScope(s);
    // The witness is taken before the call, exactly as loadNetwork's is: `send` is SYNC into a
    // multi module, so it dispatches queued events inline and the selection can move inside it.
    const quint64 gen = m_dataGen;
    const QString reply = modules().eth_wallet_backend.send(requestJson, nullptr, Timeout(kSendCallBudgetMs));
    ScopedState after = scopeSnapshot();
    const SendApplied sent = applySend(after, reply, selectionHeld(gen));
    if (sent.accepted)
        after.resendReview.clear();
    publishScope(after);
    if (!sent.accepted)
        return;

    // The outcome of the LAST send goes as this one starts: leaving it up would put a
    // receipt beside a request that has not been answered yet.
    setLastSendOutcomeJson(QString());
    setApprovalHandle(sent.handle);
    setPendingRequestId(sent.requestId);
    m_sendPoll.start();
}

void EthWalletUiBackend::pollSend()
{
    if (pendingRequestId().isEmpty()) {
        m_sendPoll.stop();
        return;
    }
    // Only a final reply ends the wait. A refusal that may yet pass is asked again: dropping
    // it leaves an approved send that nothing ever broadcasts.
    const SendPolled polled =
        sendPolled(modules().eth_wallet_backend.send_status(pendingRequestId()));
    if (!polled.settled)
        return;

    m_sendPoll.stop();
    // Published BEFORE the pending id clears, so the waiting dialog is never replaced by
    // nothing. The shell returns the user here the moment the signer answers, and a screen
    // that goes blank on arrival makes the trip look like it happened for no reason.
    const QString settledId = pendingRequestId();
    setLastSendOutcomeJson(toJsonCompact(polled.outcome));
    setApprovalHandle(QString());
    setPendingRequestId(QString());
    answerSettledDelivery(settledId);
    refresh();
    // AFTER refresh, which clears lastError on entry. Onto the wallet's own error line rather
    // than sendError: clearing pendingRequestId above closes both dialogs in the same turn, so
    // this is the only surface left standing to explain a send that did not go out.
    const QString status = polled.outcome.value(QStringLiteral("status")).toString();
    const QString reason = polled.outcome.value(QStringLiteral("reason")).toString();
    if (status != QLatin1String("broadcast") && !reason.isEmpty())
        setLastError(QStringLiteral("send %1: %2").arg(status, reason));
}

void EthWalletUiBackend::cancelSend()
{
    if (pendingRequestId().isEmpty())
        return;
    // Refused once the broadcast is claimed: the send may be on its way, and the poll says how
    // it ends. Taken, the reply is the cancelled send.
    const QString reply = modules().eth_wallet_backend.cancel_send(pendingRequestId());
    const SendPolled cancelled = sendPolled(reply);
    if (!cancelled.settled) {
        setLastError(refusal(reply, QStringLiteral("cancel")));
        return;
    }
    m_sendPoll.stop();
    const QString settledId = pendingRequestId();
    setLastSendOutcomeJson(toJsonCompact(cancelled.outcome));
    setApprovalHandle(QString());
    setPendingRequestId(QString());
    answerSettledDelivery(settledId);
}

void EthWalletUiBackend::refreshTxStatus(QString hashHex)
{
    quint64 slot = 0;
    if (selectedAccount().isEmpty() || hashHex.isEmpty())
        return;
    if (!beginClaim(m_txStatusInFlight, &slot, [this](bool on) { setTxStatusLoading(on); }))
        return;
    const quint64 gen = m_dataGen;
    // ASYNC deliberately, and this was the last synchronous one: the call runs eth_rpc's
    // verified gate and then a receipt poll, started by a click on the GUI thread. The record's
    // own chain decides which node is asked, so the account goes with the hash.
    modules().eth_wallet_backend.refresh_tx_statusAsyncResult(selectedAccount(), hashHex,
        [this, gen, slot](logos::AsyncResult<QString> res) {
            m_txStatusInFlight.release(slot);
            if (!m_txStatusInFlight.isCurrent(slot))
                return;
            if (gen == m_dataGen
                && !failed(res.ok() ? res.value : QString(), QStringLiteral("receipt")))
                loadBalancesAndHistory();
            setTxStatusLoading(false);
        },
        Timeout(kCallBudgetMs));
}

void EthWalletUiBackend::resendBlockedNonce(int chainId)
{
    QJsonObject blocked;
    for (const QJsonValue &v : QJsonDocument::fromJson(blockedNoncesJson().toUtf8()).array())
        if (v.toObject().value(QStringLiteral("chainId")).toInt() == chainId)
            blocked = v.toObject();
    if (blocked.value(QStringLiteral("resend")).toObject().isEmpty() || !pendingRequestId().isEmpty())
        return;
    quint64 slot = 0;
    if (!beginClaim(m_resendInFlight, &slot, [this](bool on) { setResendLoading(on); }, 3, kSendCallBudgetMs))
        return;
    const quint64 gen = m_dataGen;
    const QString hash = blocked.value(QStringLiteral("hash")).toString();
    if (hash.isEmpty()) {
        priceResend(blocked, slot, gen);
        return;
    }
    // A stalled row may have mined after the sender stopped asking: then there is nothing to
    // replace. Any other answer, an error included, still goes on to the review.
    modules().eth_wallet_backend.refresh_tx_statusAsyncResult(selectedAccount(), hash,
        [this, blocked, slot, gen](logos::AsyncResult<QString> res) {
            if (!m_resendInFlight.isCurrent(slot) || gen != m_dataGen)
                return endResend(slot);
            const QString status = parseObject(res.ok() ? res.value : QString())
                                       .value(QStringLiteral("status")).toString();
            if (status == QLatin1String("confirmed") || status == QLatin1String("failed")) {
                endResend(slot);
                loadBalancesAndHistory();
                return;
            }
            priceResend(blocked, slot, gen);
        },
        Timeout(kCallBudgetMs));
}

void EthWalletUiBackend::priceResend(const QJsonObject &blocked, quint64 slot, quint64 gen)
{
    const int chainId = blocked.value(QStringLiteral("chainId")).toInt();
    modules().eth_wallet_backend.suggest_feesAsyncResult(chainId,
        [this, blocked, slot, gen](logos::AsyncResult<QString> res) {
            if (!m_resendInFlight.isCurrent(slot) || gen != m_dataGen)
                return endResend(slot);
            const QString reply = res.ok() ? res.value : QString();
            const QString failure = QStringLiteral("resend nonce %1: %2")
                                        .arg(blocked.value(QStringLiteral("nonce")).toInteger());
            if (!replyOk(reply))
                return endResend(slot, failure.arg(refusal(reply, QStringLiteral("current fees"))));
            const QJsonObject tier = parseObject(reply).value(QStringLiteral("tiers")).toObject()
                                         .value(QStringLiteral("normal")).toObject();
            const ReplacementFees fees = replacementFees(
                tier, blocked.value(QStringLiteral("floorMaxFeePerGas")).toString(),
                blocked.value(QStringLiteral("floorMaxPriorityFeePerGas")).toString());
            if (!fees.error.isEmpty())
                return endResend(slot, failure.arg(fees.error));
            quoteResend(resendRequest(blocked, fees), slot, gen);
        },
        Timeout(kSendCallBudgetMs));
}

void EthWalletUiBackend::quoteResend(const QJsonObject &request, quint64 slot, quint64 gen)
{
    modules().eth_wallet_backend.prepare_sendAsyncResult(toJsonCompact(request),
        [this, request, slot, gen](logos::AsyncResult<QString> res) {
            if (!m_resendInFlight.isCurrent(slot) || gen != m_dataGen)
                return endResend(slot);
            const QString reply = res.ok() ? res.value : QString();
            if (!replyOk(reply))
                return endResend(slot, QStringLiteral("resend nonce %1: %2")
                                           .arg(request.value(QStringLiteral("nonce")).toInteger())
                                           .arg(reply.isEmpty() ? QStringLiteral("the backend did not answer")
                                                                : replyError(reply)));
            endResend(slot);
            // Reviewed before it is sent: Confirm goes out through submitSend like any send.
            ScopedState s = scopeSnapshot();
            s.resendReview = toJsonCompact(QJsonObject{{QStringLiteral("request"), request},
                                                       {QStringLiteral("quote"), parseObject(reply)}});
            publishScope(s);
        },
        Timeout(kSendCallBudgetMs));
}

void EthWalletUiBackend::dismissResend()
{
    ScopedState s = scopeSnapshot();
    s.resendReview.clear();
    publishScope(s);
}

void EthWalletUiBackend::endResend(quint64 slot, const QString &error)
{
    m_resendInFlight.release(slot);
    if (m_resendInFlight.isCurrent(slot))
        setResendLoading(false);
    if (!error.isEmpty())
        setLastError(error);
}

void EthWalletUiBackend::fetchTxDetails(QString hashHex)
{
    quint64 slot = 0;
    if (selectedAccount().isEmpty() || hashHex.isEmpty())
        return;
    if (!beginClaim(m_detailsInFlight, &slot, [this](bool on) { setTxDetailsLoading(on); }))
        return;
    const quint64 gen = m_dataGen;
    // ASYNC deliberately: two JSON-RPC round trips on the row's own chain, behind eth_rpc's
    // verified gate, started by a click on the GUI thread. The hash the call was made FOR
    // travels with it — the reply is published only for that transaction.
    modules().eth_wallet_backend.get_tx_detailsAsyncResult(selectedAccount(), hashHex,
        [this, gen, slot, hashHex](logos::AsyncResult<QString> res) {
            m_detailsInFlight.release(slot);
            if (!m_detailsInFlight.isCurrent(slot))
                return;
            if (gen == m_dataGen) {
                ScopedState s = scopeSnapshot();
                applyTxDetails(s, res.ok() ? res.value : QString(), hashHex);
                publishScope(s);
            }
            setTxDetailsLoading(false);
        },
        Timeout(kCallBudgetMs));
}

void EthWalletUiBackend::pollVerifiedProxy()
{
    // A tick that could not even ask has still learned nothing, and silence is what the
    // staleness bound counts — one unanswered probe would otherwise hold "ready" on screen
    // forever. Counted here, not in the slot below, which anything may call for free.
    if (m_vpInFlight.busy())
        applyVerifiedProxy(QString());
    else
        refreshVerifiedProxy();
}

void EthWalletUiBackend::refreshVerifiedProxy()
{
    // ASYNC deliberately: this runs on the GUI thread, and eth_rpc spends its probe and
    // modules-state budgets before answering when the proxy is not installed. The guard is
    // a DEADLINE: a callback that never fires must not wedge the probe shut for good.
    quint64 slot = 0;
    if (!m_vpInFlight.take(kOneCallBudgetMs, &slot))
        return;
    modules().eth_wallet_backend.verified_proxy_stateAsyncResult(
        [this, slot](logos::AsyncResult<QString> verdict) {
            m_vpInFlight.release(slot);
            // A failed call is silence, never a verdict — the plain Async twin cannot say.
            applyVerifiedProxy(verdict.ok()
                ? verdictForChain(verdict.value, shown().chainId) : QString());
        },
        Timeout(kCallBudgetMs));
}

void EthWalletUiBackend::refreshPending()
{
    quint64 slot = 0;
    if (selectedAccount().isEmpty() || !m_pendingInFlight.take(kOneCallBudgetMs, &slot))
        return;
    const quint64 gen = m_dataGen;
    // ASYNC deliberately: a sweep spends eth_rpc's probe budget plus one receipt RPC per due
    // row, and this fires every 5s on the GUI thread — the one moment the user is watching.
    // A failed sweep leaves the row pending and the schedule retries, so it is not an error
    // the user has to read — only one the guard has to survive.
    modules().eth_wallet_backend.refresh_pendingAsyncResult(selectedAccount(),
        [this, gen, slot](logos::AsyncResult<QString>) {
            m_pendingInFlight.release(slot);
            if (gen == m_dataGen)
                loadBalancesAndHistory();
        },
        Timeout(kCallBudgetMs));
}

void EthWalletUiBackend::adoptTokenSort(const QString &reply, quint64 issuedAt)
{
    const QString order = adoptedTokenSort(reply, issuedAt, m_sortChoiceGen);
    if (!order.isEmpty())
        setTokenSort(order);
}

void EthWalletUiBackend::chooseTokenSort(QString order)
{
    // Counted BEFORE the call: set_token_sort is synchronous into a `multi` backend, so it
    // pumps the event loop, and a listing issued under the previous order can land inside it
    // carrying that order back over the one just chosen.
    ++m_sortChoiceGen;
    // Synchronous: it writes one string in the composer's settings and reaches no chain.
    // The rows are BUILT in that order, so both listings are re-read.
    const QString reply = modules().eth_wallet_backend.set_token_sort(order);
    if (failed(reply, QStringLiteral("token order")))
        return;
    setTokenSort(order);
}

// Both writers re-read the book rather than editing the published copy: the backend orders
// it, and a view that inserted a row itself would show an order the next read undoes.
bool EthWalletUiBackend::saveContact(QString address, QString name)
{
    const QString reply = modules().eth_wallet_backend.save_contact(address, name);
    if (!replyOk(reply)) {
        setContactsError(replyError(reply));
        return false;
    }
    setContactsError(QString());
    loadContacts();
    return true;
}

void EthWalletUiBackend::forgetContact(QString address)
{
    const QString reply = modules().eth_wallet_backend.forget_contact(address);
    if (!replyOk(reply)) {
        setContactsError(replyError(reply));
        return;
    }
    setContactsError(QString());
    loadContacts();
}

void EthWalletUiBackend::loadContacts()
{
    const QString reply = modules().eth_wallet_backend.list_contacts();
    // A failed read KEEPS the book that is on screen, exactly as the account names do: an
    // empty picker tab is indistinguishable from "you have no contacts", and it is not that.
    // Locked is the exception: what was read under the key goes with it.
    const bool locked = parseObject(reply).value(QStringLiteral("code")).toString() == QLatin1String("locked");
    setContactsLocked(locked);
    if (locked)
        setContactsJson(QStringLiteral("[]"));
    else if (replyOk(reply))
        setContactsJson(member(reply, "contacts"));
}

// ── another app's transactions: evm.transactions.send ────────────────────────────────

void EthWalletUiBackend::openIntentReview(const QString &requestJson, const QString &dispatch)
{
    QStringList held;
    for (const QJsonValue &v : QJsonDocument::fromJson(accountsJson().toUtf8()).array())
        held << v.toString();
    QList<int> allowedChains;
    for (const QJsonValue &v : QJsonDocument::fromJson(networksJson().toUtf8()).array())
        allowedChains << v.toObject().value(QStringLiteral("chainId")).toInt();
    // Busy while a send waits on a signer, and while the review on screen is being sent: a
    // delivery displacing it then would be told `cancelled` about a send that goes out.
    const bool busy = !pendingRequestId().isEmpty() || !m_deliveries.submitting.isEmpty();
    const IntentSendChecked checked = checkIntentSend(requestJson, shown(), held, allowedChains, busy);
    if (!checked.ok) {
        // Answered from here, and the review on screen stays: nothing of it reached the human.
        qInfo().noquote() << "eth_wallet_ui: evm.transactions.send from"
                          << parseObject(requestJson).value(QStringLiteral("requester")).toString()
                          << "refused:" << checked.error << "-" << checked.detail;
        respondIntent(dispatch, false, QJsonObject{{QStringLiteral("code"), checked.error},
                                                   {QStringLiteral("detail"), checked.detail}},
                      checked.error);
        m_deliveredAt.remove(dispatch);
        return;
    }
    // One review at a time: the delivery it replaces hears so.
    const QString displaced = m_deliveries.open(dispatch);
    respondIntent(displaced, false, QJsonObject{}, QStringLiteral("cancelled"));
    m_deliveredAt.remove(displaced);
    qInfo().noquote() << "eth_wallet_ui: evm.transactions.send from"
                      << checked.review.value(QStringLiteral("requester")).toString() << "is under review";
    setIntentSendJson(toJsonCompact(checked.review));
    priceIntentReview();
}

void EthWalletUiBackend::priceIntentReview()
{
    const QJsonObject review = parseObject(intentSendJson());
    const QString forRequest = review.value(QStringLiteral("requestId")).toString();
    if (forRequest.isEmpty() || review.contains(QStringLiteral("fee")) || review.contains(QStringLiteral("feeError")))
        return;
    // One at a time. The one under way prices this review as it lands.
    if (!m_intentPricing.isEmpty())
        return;
    QStringList held;
    for (const QJsonValue &v : QJsonDocument::fromJson(accountsJson().toUtf8()).array())
        held << v.toString();
    QList<int> allowedChains;
    for (const QJsonValue &v : QJsonDocument::fromJson(networksJson().toUtf8()).array())
        allowedChains << v.toObject().value(QStringLiteral("chainId")).toInt();
    const IntentSendChecked checked = checkIntentSend(
        toJsonCompact(QJsonObject{{QStringLiteral("requestId"), forRequest},
                                  {QStringLiteral("requester"), review.value(QStringLiteral("requester"))},
                                  {QStringLiteral("params"), review}}),
        shown(), held, allowedChains, false);
    if (!checked.ok)
        return;
    m_intentPricing = forRequest;
    setIntentSendPricing(true);
    // Priced so the human sees the ceiling before deciding. A refusal here is shown and stops
    // nothing: the sender refuses again at `send` if it still cannot be paid for.
    modules().tx_sender_module.prepareAsyncResult(toJsonCompact(checked.senderRequest),
        [this, forRequest](logos::AsyncResult<QString> res) {
            m_intentPricing.clear();
            setIntentSendPricing(false);
            QJsonObject cur = parseObject(intentSendJson());
            // The review may have moved on: a price for another request is not this one's,
            // and the one on screen is priced now instead.
            if (cur.value(QStringLiteral("requestId")).toString() != forRequest) {
                priceIntentReview();
                return;
            }
            const QString reply = res.ok() ? res.value : QString();
            if (replyOk(reply))
                cur.insert(QStringLiteral("fee"), parseObject(reply));
            else
                cur.insert(QStringLiteral("feeError"),
                           reply.isEmpty() ? QStringLiteral("the sender did not answer") : replyError(reply));
            setIntentSendJson(toJsonCompact(cur));
        },
        Timeout(kSendCallBudgetMs));
}

void EthWalletUiBackend::acceptIntentSend(QString requestId)
{
    const QJsonObject review = parseObject(intentSendJson());
    // Only the review on screen, once it is priced: Send names what the person read.
    if (review.isEmpty() || review.value(QStringLiteral("requestId")).toString() != requestId
        || (!review.contains(QStringLiteral("fee")) && !review.contains(QStringLiteral("feeError"))))
        return;
    const QString dispatch = requestId;
    // Too close to intents_module's deadline for the send to answer before it: the asker would
    // hear `timeout` about a send that goes out.
    const auto at = m_deliveredAt.constFind(dispatch);
    if (at == m_deliveredAt.cend() || !deliveryCanStillSend(at->elapsed(), kSendCallBudgetMs)) {
        endIntentReview(dispatch, QStringLiteral("timeout"), QJsonObject{});
        return;
    }
    quint64 slot = 0;
    if (!m_deliveries.submit(dispatch) || !m_intentSendInFlight.take(kOneSendCallBudgetMs, &slot)) {
        if (m_deliveries.submitting == dispatch)
            m_deliveries.submitFailed();
        return;
    }
    setIntentSendSubmitting(true);
    QStringList held;
    for (const QJsonValue &v : QJsonDocument::fromJson(accountsJson().toUtf8()).array())
        held << v.toString();
    QList<int> allowedChains;
    for (const QJsonValue &v : QJsonDocument::fromJson(networksJson().toUtf8()).array())
        allowedChains << v.toObject().value(QStringLiteral("chainId")).toInt();
    // Re-checked against the wallet as it stands NOW, not as it stood when the review opened:
    // the account or the network may have moved under the dialog.
    const IntentSendChecked checked = checkIntentSend(
        toJsonCompact(QJsonObject{{QStringLiteral("requestId"), review.value(QStringLiteral("requestId"))},
                                  {QStringLiteral("requester"), review.value(QStringLiteral("requester"))},
                                  {QStringLiteral("params"), review}}),
        shown(), held, allowedChains, !pendingRequestId().isEmpty());
    if (!checked.ok) {
        m_intentSendInFlight.release(slot);
        m_deliveries.submitFailed();
        setIntentSendSubmitting(false);
        endIntentReview(dispatch, checked.error, QJsonObject{{QStringLiteral("code"), checked.error},
                                                             {QStringLiteral("detail"), checked.detail}});
        return;
    }
    const quint64 gen = m_dataGen;
    modules().tx_sender_module.sendAsyncResult(toJsonCompact(checked.senderRequest),
        [this, slot, gen, dispatch](logos::AsyncResult<QString> res) {
            m_intentSendInFlight.release(slot);
            setIntentSendSubmitting(false);
            const QString reply = res.ok() ? res.value : QString();
            if (!replyOk(reply)) {
                m_deliveries.submitFailed();
                // Shown on the review, which stays up: the human may decline, and the app's
                // author can read why. Not a scoped error — the request is the app's.
                QJsonObject cur = parseObject(intentSendJson());
                if (cur.value(QStringLiteral("requestId")).toString() == dispatch) {
                    cur.insert(QStringLiteral("sendError"),
                               reply.isEmpty() ? QStringLiteral("the sender did not answer") : replyError(reply));
                    setIntentSendJson(toJsonCompact(cur));
                }
                return;
            }
            ScopedState after = scopeSnapshot();
            const SendApplied sent = applySend(after, reply, selectionHeld(gen));
            publishScope(after);
            if (!sent.accepted) {
                m_deliveries.submitFailed();
                return;
            }
            // From here it is the wallet's own pending send: the same poll, the same signer
            // hand-off and the same outcome dialog. The review closes as the id lands.
            m_deliveries.accepted(sent.requestId);
            setLastSendOutcomeJson(QString());
            setPendingRequestId(sent.requestId);
            setIntentSendJson(QString());
            m_sendPoll.start();
            // intents_module started over while it was handed over: nobody hears how it ends.
            if (!m_deliveredAt.contains(dispatch)) {
                m_deliveries.settled(sent.requestId);
                cancelSend();
                return;
            }
            setApprovalHandle(sent.handle);
        },
        Timeout(kSendCallBudgetMs));
}

void EthWalletUiBackend::declineIntentSend(QString requestId)
{
    endIntentReview(requestId, QStringLiteral("cancelled"), QJsonObject{});
}

void EthWalletUiBackend::endIntentReview(const QString &dispatch, const QString &error, const QJsonObject &data)
{
    if (m_deliveries.close(dispatch).isEmpty())
        return;
    m_deliveredAt.remove(dispatch);
    respondIntent(dispatch, false, data, error);
    if (parseObject(intentSendJson()).value(QStringLiteral("requestId")).toString() == dispatch)
        setIntentSendJson(QString());
}

void EthWalletUiBackend::deliveryDeadlinePassed(const QString &dispatch)
{
    switch (deliveryDeadline(m_deliveries, dispatch)) {
    case DeliveryDeadline::DropReview:
        qInfo().noquote() << "eth_wallet_ui: evm.transactions.send" << dispatch << "reached its deadline under review";
        endIntentReview(dispatch, QStringLiteral("timeout"), QJsonObject{});
        break;
    case DeliveryDeadline::CancelSend:
        // Still waiting on a signer: withdrawn, so it can't go out after its asker heard
        // `timeout`. Settling answers the asker `cancelled` first.
        qInfo().noquote() << "eth_wallet_ui: evm.transactions.send" << dispatch << "reached its deadline at the signer";
        cancelSend();
        break;
    case DeliveryDeadline::Nothing:
        break;
    }
    m_deliveredAt.remove(dispatch);
}

// ── intents_module: answering ──────────────────────────────────────────────────────────

QString EthWalletUiBackend::deliver(const QString &dispatch, const QString &intent,
                                    const QString &paramsJson, const QString &requester)
{
    if (intent != QLatin1String("evm.transactions.send"))
        return QStringLiteral("{\"ok\":false}");
    // Taken at once; checked and put on screen after this call returns. Its deadline runs
    // from now, as intents_module's does.
    QElapsedTimer taken;
    taken.start();
    m_deliveredAt.insert(dispatch, taken);
    QTimer::singleShot(kDeliveryBackstopMs - kDeliveryMarginMs, this,
                       [this, dispatch] { deliveryDeadlinePassed(dispatch); });
    const QJsonObject request{{QStringLiteral("requestId"), dispatch},
                              {QStringLiteral("requester"), requester},
                              {QStringLiteral("params"), parseObject(paramsJson)}};
    QTimer::singleShot(0, this, [this, dispatch, request] { openIntentReview(toJsonCompact(request), dispatch); });
    return QStringLiteral("{\"ok\":true}");
}

void EthWalletUiBackend::intentsRestarted()
{
    qInfo() << "eth_wallet_ui: intents_module started over; its requests are gone";
    // Asked: none of it settles now.
    const QJsonObject handoff = m_handoffAsk.restarted();
    if (!handoff.isEmpty())
        setHandoffJson(toJsonCompact(handoff));
    const QJsonObject unlock = m_unlockAsk.restarted();
    if (!unlock.isEmpty())
        setUnlockJson(toJsonCompact(unlock));
    const QJsonObject approval = m_approvalAsk.restarted();
    if (!approval.isEmpty())
        publishApprovalAsk(approval);
    // Delivered: no asker is left to answer. The review comes down unanswered, and a send made
    // for one is withdrawn: now if it waits on a signer, as it lands if it is being handed over.
    m_deliveredAt.clear();
    const QString reviewing = m_deliveries.close(m_deliveries.reviewing);
    if (!reviewing.isEmpty()
        && parseObject(intentSendJson()).value(QStringLiteral("requestId")).toString() == reviewing)
        setIntentSendJson(QString());
    if (!m_deliveries.settled(m_deliveries.sendRequestId).isEmpty())
        cancelSend();
}

void EthWalletUiBackend::answerSettledDelivery(const QString &requestId)
{
    const QString dispatch = m_deliveries.settled(requestId);
    if (dispatch.isEmpty())
        return;
    m_deliveredAt.remove(dispatch);
    const IntentAnswer a = answerFromOutcome(lastSendOutcomeJson(), requestId);
    respondIntent(dispatch, a.ok, a.result, a.error);
}

// ── intents_module: asking ─────────────────────────────────────────────────────────────

void EthWalletUiBackend::askThrough(IntentAsk &ask, const QString &intent, const QJsonObject &params,
                                    const QJsonObject &opened, const Publish &publish)
{
    withdraw(ask.begin(opened));
    publish(ask.state(QStringLiteral("asking")));
    if (!isContextReady()) {
        publish(ask.state(QStringLiteral("error"), QStringLiteral("failed")));
        return;
    }
    const int n = ask.number;
    modules().bind_intents(kIntentsModule).requestAsyncResult(intent, toJsonCompact(params),
        [this, &ask, n, publish](logos::AsyncResult<QString> reply) {
            IntentAsk::Open stale;
            const QJsonObject s = ask.requested(n, reply.ok(), parseObject(reply.value), &stale);
            withdraw(stale);
            if (s.isEmpty())
                return;
            publish(s);
            // It may have settled before this reply.
            if (s.value(QStringLiteral("state")).toString() == QLatin1String("waiting"))
                fetchIntentResult(ask, ask.handle, publish);
        },
        Timeout(kIntentsCallMs));
}

void EthWalletUiBackend::fetchIntentResult(IntentAsk &ask, const QString &handle, const Publish &publish)
{
    if (handle.isEmpty() || handle != ask.handle || !isContextReady())
        return;
    modules().bind_intents(kIntentsModule).resultAsyncResult(handle, ask.receipt,
        [this, &ask, handle, publish](logos::AsyncResult<QString> reply) {
            const QJsonObject s = ask.resulted(handle, reply.ok(), parseObject(reply.value));
            if (!s.isEmpty())
                publish(s);
        },
        Timeout(kIntentsCallMs));
}

void EthWalletUiBackend::withdraw(const IntentAsk::Open &open)
{
    if (open.handle.isEmpty() || !isContextReady())
        return;
    modules().bind_intents(kIntentsModule).cancelAsyncResult(open.handle, open.receipt,
        [](logos::AsyncResult<QString>) {}, Timeout(kIntentsCallMs));
}

void EthWalletUiBackend::askHandoff(const QString &intent)
{
    askThrough(m_handoffAsk, intent, QJsonObject(), QJsonObject{{QStringLiteral("intent"), intent}},
               [this](const QJsonObject &s) { setHandoffJson(toJsonCompact(s)); });
}

void EthWalletUiBackend::askManageAccounts() { askHandoff(QStringLiteral("evm.accounts.manage")); }
void EthWalletUiBackend::askConfigureRpc() { askHandoff(QStringLiteral("evm.rpc.configure")); }
void EthWalletUiBackend::askOperateVerifiedRouting() { askHandoff(QStringLiteral("evm.verified_routing.operate")); }
void EthWalletUiBackend::askConfigureTokenLists() { askHandoff(QStringLiteral("evm.token_lists.configure")); }

void EthWalletUiBackend::askUnlockWallets(QString paramsJson)
{
    askThrough(m_unlockAsk, QStringLiteral("wallets.unlock"), parseObject(paramsJson), QJsonObject(),
               [this](const QJsonObject &s) {
                   setUnlockJson(toJsonCompact(s));
                   if (s.value(QStringLiteral("state")).toString() == QLatin1String("ok"))
                       refreshAccounts();
               });
}

void EthWalletUiBackend::setApprovalHandle(const QString &handle)
{
    if (handle == pendingApprovalHandle())
        return;
    // The signer asked about the previous send has nothing left to approve.
    if (!pendingApprovalHandle().isEmpty())
        withdraw(m_approvalAsk.drop());
    setPendingApprovalHandle(handle);
    if (handle.isEmpty())
        return;
    askThrough(m_approvalAsk, QStringLiteral("evm.signing.approve"),
               QJsonObject{{QStringLiteral("handle"), handle}},
               QJsonObject{{QStringLiteral("handle"), handle}},
               [this](const QJsonObject &s) { publishApprovalAsk(s); });
}

void EthWalletUiBackend::publishApprovalAsk(const QJsonObject &state)
{
    // Published first: the view reads it against the send still waiting.
    setApprovalAskJson(toJsonCompact(state));
    // ADVISORY: `send_status` settles a send. A closed path withdraws the record rather than
    // leaving it to expire; anything else leaves it to the person and the poll.
    const QString handle = state.value(QStringLiteral("handle")).toString();
    if (state.value(QStringLiteral("state")).toString() == QLatin1String("error")
        && intentPathIsClosed(state.value(QStringLiteral("error")).toString())
        && !handle.isEmpty() && handle == pendingApprovalHandle())
        cancelSend();
}

void EthWalletUiBackend::respondIntent(const QString &dispatch, bool ok, const QJsonObject &data,
                                       const QString &error)
{
    if (dispatch.isEmpty() || !isContextReady())
        return;
    modules().bind_intents(kIntentsModule).respondAsync(dispatch, ok, toJsonCompact(data),
        ok ? QString() : intentsModuleError(error), [](QString) {}, Timeout(kIntentsCallMs));
}
