#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QStringList>

#include "eth_wallet_ui_scope.h"

// Another app's request to send transactions from this wallet — `evm.transactions.send` —
// checked and reshaped here, as pure functions doctests/test_intent_send.cpp runs. The app
// hands over calls and a purpose; it never sees a key, and it is answered only once the send
// has settled, with every hash or with why not. What settled means is `sendPolled`, which
// doctests/test_send_status.cpp runs.

/// The most calls one request may carry: the sender's own bundle limit.
constexpr int kMaxIntentCalls = 8;
constexpr int kMaxIntentPurposeChars = 256;

struct IntentSendChecked {
    bool ok = false;
    /// `bad_request` for a payload that cannot be fixed by retrying it unchanged; `busy` for
    /// a wallet already sending; empty on success.
    QString error;
    /// Why, in words the app's author can act on. Empty on success.
    QString detail;
    /// What the review dialog shows: `{ requestId, requester, chainId, from, purpose, calls }`.
    QJsonObject review;
    /// What tx_sender_module is handed on acceptance: `{ chainId, from, purpose, calls, tier }`.
    QJsonObject senderRequest;
};

inline bool looksLikeAddress(const QString &s)
{
    if (s.size() != 42 || !s.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
        return false;
    for (int i = 2; i < s.size(); ++i) {
        const QChar c = s.at(i);
        if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f'))
              || (c >= QLatin1Char('A') && c <= QLatin1Char('F'))))
            return false;
    }
    return true;
}

/// Check a request against the wallet as it stands. `shown` supplies the default account and
/// UI-local chain cursor, `allowedChains` is eth_rpc's enabled in-scope set, `accounts` the
/// keystore roster, and `sending` whether a send is already awaiting a human.
inline IntentSendChecked checkIntentSend(const QString &requestJson, const Selection &shown,
                                         const QStringList &accounts,
                                         const QList<int> &allowedChains, bool sending)
{
    IntentSendChecked out;
    const QJsonObject r = parseObject(requestJson);
    const QString requestId = r.value(QStringLiteral("requestId")).toString();
    const QString requester = r.value(QStringLiteral("requester")).toString();
    const QJsonObject p = r.value(QStringLiteral("params")).toObject();
    auto refuse = [&](const QString &code, const QString &why) {
        out.error = code;
        out.detail = why;
        return out;
    };
    if (requestId.isEmpty())
        return refuse(QStringLiteral("bad_request"), QStringLiteral("no request id"));
    if (sending)
        return refuse(QStringLiteral("busy"), QStringLiteral("the wallet is already waiting on a send"));
    if (shown.chainId == 0 || shown.account.isEmpty())
        return refuse(QStringLiteral("busy"), QStringLiteral("the wallet has no account or network selected"));

    const QJsonValue chainV = p.value(QStringLiteral("chainId"));
    int chainId = shown.chainId;
    if (!chainV.isUndefined() && !chainV.isNull()) {
        if (!chainV.isDouble() || chainV.toDouble() != chainV.toInt())
            return refuse(QStringLiteral("bad_request"), QStringLiteral("chainId must be an integer"));
        chainId = chainV.toInt();
    }
    if (chainId <= 0 || !allowedChains.contains(chainId))
        return refuse(QStringLiteral("bad_request"),
                      QStringLiteral("chain %1 is not enabled and in scope").arg(chainId));
    QString from = p.value(QStringLiteral("from")).toString().trimmed();
    if (from.isEmpty()) {
        from = shown.account;
    } else {
        const bool held = std::any_of(accounts.begin(), accounts.end(), [&](const QString &a) {
            return a.compare(from, Qt::CaseInsensitive) == 0;
        });
        if (!held)
            return refuse(QStringLiteral("bad_request"), QStringLiteral("this wallet holds no account %1").arg(from));
    }
    const QString purpose = p.value(QStringLiteral("purpose")).toString().trimmed();
    if (purpose.isEmpty())
        return refuse(QStringLiteral("bad_request"), QStringLiteral("a purpose is required: the human reads it"));
    if (purpose.size() > kMaxIntentPurposeChars)
        return refuse(QStringLiteral("bad_request"), QStringLiteral("the purpose is longer than %1 characters").arg(kMaxIntentPurposeChars));
    const QJsonArray calls = p.value(QStringLiteral("calls")).toArray();
    if (calls.isEmpty())
        return refuse(QStringLiteral("bad_request"), QStringLiteral("no calls"));
    if (calls.size() > kMaxIntentCalls)
        return refuse(QStringLiteral("bad_request"), QStringLiteral("more than %1 calls").arg(kMaxIntentCalls));
    QJsonArray cleaned;
    for (int i = 0; i < calls.size(); ++i) {
        const QJsonObject c = calls.at(i).toObject();
        const QString to = c.value(QStringLiteral("to")).toString().trimmed();
        if (!looksLikeAddress(to))
            return refuse(QStringLiteral("bad_request"), QStringLiteral("call %1 has no `to` address").arg(i + 1));
        const QString data = c.value(QStringLiteral("data")).toString().trimmed();
        if (!data.isEmpty() && (!data.startsWith(QLatin1String("0x")) || data.size() % 2 != 0))
            return refuse(QStringLiteral("bad_request"), QStringLiteral("call %1 has calldata that is not 0x-hex").arg(i + 1));
        QJsonObject k{{QStringLiteral("to"), to}};
        const QString value = c.value(QStringLiteral("value")).toVariant().toString().trimmed();
        if (!value.isEmpty())
            k.insert(QStringLiteral("value"), value);
        if (!data.isEmpty())
            k.insert(QStringLiteral("data"), data);
        const QString gas = c.value(QStringLiteral("gasLimit")).toVariant().toString().trimmed();
        if (!gas.isEmpty())
            k.insert(QStringLiteral("gasLimit"), gas);
        const QString label = c.value(QStringLiteral("label")).toString().trimmed();
        k.insert(QStringLiteral("label"), label.isEmpty() ? QStringLiteral("Call %1").arg(i + 1) : label.left(120));
        // The requester's own metadata rides along, stamped with who asked so the row can be
        // told apart from the wallet's own later — the sender's `origin` attests the same.
        QJsonObject meta = c.value(QStringLiteral("meta")).toObject();
        meta.insert(QStringLiteral("app"), requester);
        meta.insert(QStringLiteral("intent"), QStringLiteral("evm.transactions.send"));
        k.insert(QStringLiteral("meta"), meta);
        cleaned.append(k);
    }
    QString tier = p.value(QStringLiteral("tier")).toString().trimmed();
    if (tier.isEmpty())
        tier = QStringLiteral("normal");
    if (tier != QLatin1String("slow") && tier != QLatin1String("normal") && tier != QLatin1String("fast"))
        return refuse(QStringLiteral("bad_request"), QStringLiteral("tier must be slow, normal or fast"));

    out.ok = true;
    out.review = QJsonObject{
        {QStringLiteral("requestId"), requestId},
        {QStringLiteral("requester"), requester},
        {QStringLiteral("chainId"), chainId},
        {QStringLiteral("from"), from},
        {QStringLiteral("purpose"), purpose},
        {QStringLiteral("tier"), tier},
        {QStringLiteral("calls"), cleaned},
    };
    out.senderRequest = QJsonObject{
        {QStringLiteral("chainId"), chainId},
        {QStringLiteral("from"), from},
        {QStringLiteral("purpose"), purpose},
        {QStringLiteral("calls"), cleaned},
        {QStringLiteral("tier"), tier},
    };
    return out;
}

// Compatibility overload for focused callers that model only the cursor chain. Production
// passes eth_rpc's complete in-scope set through the overload above.
inline IntentSendChecked checkIntentSend(const QString &requestJson, const Selection &shown,
                                         const QStringList &accounts, bool sending)
{
    return checkIntentSend(requestJson, shown, accounts, QList<int>{shown.chainId}, sending);
}

/// What one `send_status` reply means for the send on screen. Not `settled`: ask again. Settled:
/// the poll stops, and `outcome` — `{ status, hash?, hashes?, reason? }` — is what it came to.
struct SendPolled {
    bool settled = false;
    QJsonObject outcome;
};

/// The sender's `final` decides, a refusal's included: one that may yet pass is asked again, or
/// an approved send is never broadcast. A backend that predates `final` is read the way it
/// behaves — `awaitingApproval` and `broadcasting` still move, and no refusal is final. A final
/// refusal is a send the sender no longer holds, and settles `failed` in its words. A
/// `cancel_send` reply reads the same: taken, it is the cancelled send; refused, the broadcast
/// is already claimed and the poll says how it ends.
inline SendPolled sendPolled(const QString &reply)
{
    SendPolled p;
    const QJsonObject r = parseObject(reply);
    const bool ok = r.value(QStringLiteral("ok")).toBool();
    const QString status = r.value(QStringLiteral("status")).toString();
    const QJsonValue fin = r.value(QStringLiteral("final"));
    p.settled = fin.isBool() ? fin.toBool()
                             : ok && status != QLatin1String("awaitingApproval")
                                   && status != QLatin1String("broadcasting");
    if (!p.settled)
        return p;
    if (!ok) {
        p.outcome = QJsonObject{{QStringLiteral("status"), QStringLiteral("failed")},
                                {QStringLiteral("reason"), replyError(reply)}};
        return p;
    }
    p.outcome = QJsonObject{{QStringLiteral("status"), status}};
    for (const auto &key : {QStringLiteral("hash"), QStringLiteral("reason")}) {
        const QString v = r.value(key).toString();
        if (!v.isEmpty())
            p.outcome.insert(key, v);
    }
    // Every hash of the send: a bundle another app asked for is more than one, and the app
    // is answered with all of them.
    if (r.contains(QStringLiteral("hashes")))
        p.outcome.insert(QStringLiteral("hashes"), r.value(QStringLiteral("hashes")));
    return p;
}

/// The answer to the requester once the send has settled, from the wallet's own outcome
/// record. `ok` only for a broadcast; every other status is the error, in the sender's word.
struct IntentAnswer {
    bool ok = false;
    QJsonObject result;
    QString error;
};

inline IntentAnswer answerFromOutcome(const QString &lastSendOutcomeJson, const QString &sendRequestId)
{
    IntentAnswer a;
    const QJsonObject o = parseObject(lastSendOutcomeJson);
    const QString status = o.value(QStringLiteral("status")).toString();
    if (status.isEmpty())
        return a;
    a.result = QJsonObject{{QStringLiteral("status"), status}, {QStringLiteral("requestId"), sendRequestId}};
    if (o.contains(QStringLiteral("hash")))
        a.result.insert(QStringLiteral("hash"), o.value(QStringLiteral("hash")));
    if (o.contains(QStringLiteral("hashes")))
        a.result.insert(QStringLiteral("hashes"), o.value(QStringLiteral("hashes")));
    if (status == QLatin1String("broadcast")) {
        a.ok = true;
        return a;
    }
    a.error = status;
    const QString reason = o.value(QStringLiteral("reason")).toString();
    if (!reason.isEmpty())
        a.result.insert(QStringLiteral("reason"), reason);
    return a;
}

/// The code intents_module passes on for one of the wallet's own refusal or outcome words. A
/// provider may report bad_request, cancelled, timeout and failed only, and anything else
/// reaches the requester as failed. The wallet's word still goes in the answer's data (`code`
/// for a refusal, `status` for an outcome), though intents_module today hands a requester the
/// data of an ok answer only. A signer's rejection is the person saying no, as a declined
/// review is.
inline QString intentsModuleError(const QString &word)
{
    if (word == QLatin1String("bad_request") || word == QLatin1String("cancelled")
        || word == QLatin1String("timeout"))
        return word;
    if (word == QLatin1String("rejected"))
        return QStringLiteral("cancelled");
    return QStringLiteral("failed");
}

/// The deliveries of `evm.transactions.send` intents_module hands this wallet, from the review
/// on screen to the send it became, and who hears what. One review at a time: a newer delivery
/// ends the one on screen, and its asker hears `cancelled`, but never while that one's send is
/// being handed to the sender. Then the wallet is busy and the newer one is refused (the
/// backend checks `submitting` with the rest of checkIntentSend's `sending`). Pure, so
/// doctests/test_intent_send.cpp runs it.
struct IntentDeliveries {
    /// The delivery whose review is on screen. Empty for none.
    QString reviewing;
    /// Its send, handed to the sender and not answered yet. The review stays up, busy.
    QString submitting;
    /// The delivery whose accepted send is pending on a signer, and that send's request id.
    QString sending;
    QString sendRequestId;

    /// A review opens for `dispatch`. Returns the delivery it displaced, to be answered
    /// `cancelled`. Never called while `submitting`: that is busy.
    QString open(const QString &dispatch)
    {
        const QString was = reviewing;
        reviewing = dispatch;
        return was == dispatch ? QString() : was;
    }
    /// The review for `dispatch` ended without a send: declined, refused or past its deadline.
    /// Returns it, to answer; nothing when it isn't the one on screen, or its send is being
    /// submitted.
    QString close(const QString &dispatch)
    {
        if (dispatch.isEmpty() || dispatch != reviewing || !submitting.isEmpty())
            return QString();
        reviewing.clear();
        return dispatch;
    }
    /// Send was pressed on the review for `dispatch`. Only the one on screen, once.
    bool submit(const QString &dispatch)
    {
        if (dispatch.isEmpty() || dispatch != reviewing || !submitting.isEmpty())
            return false;
        submitting = dispatch;
        return true;
    }
    /// The sender refused it: the review stays up, and may be declined or sent again.
    void submitFailed() { submitting.clear(); }
    /// The sender took it as `requestId`: it leaves the screen and waits on a signer.
    void accepted(const QString &requestId)
    {
        sending = submitting;
        sendRequestId = requestId;
        if (reviewing == submitting)
            reviewing.clear();
        submitting.clear();
    }
    /// The send `requestId` settled. Returns the delivery waiting on it, if it was one.
    QString settled(const QString &requestId)
    {
        if (sending.isEmpty() || requestId != sendRequestId)
            return QString();
        const QString was = sending;
        sending.clear();
        sendRequestId.clear();
        return was;
    }
};

/// intents_module gives a provider that took a delivery this long to answer it, then answers
/// its asker `timeout` itself (intent_broker.h, backstopMs). The wallet ends the delivery
/// first, with this margin, and starts no send that could outlive it.
constexpr int kDeliveryBackstopMs = 10 * 60 * 1000;
constexpr int kDeliveryMarginMs = 15000;

/// What reaching a delivery's deadline means for it.
enum class DeliveryDeadline { Nothing, DropReview, CancelSend };
inline DeliveryDeadline deliveryDeadline(const IntentDeliveries &d, const QString &dispatch)
{
    if (dispatch.isEmpty())
        return DeliveryDeadline::Nothing;
    if (dispatch == d.sending)
        return DeliveryDeadline::CancelSend;
    if (dispatch == d.reviewing && d.submitting.isEmpty())
        return DeliveryDeadline::DropReview;
    return DeliveryDeadline::Nothing;
}
/// Whether a send may still start for a delivery taken `elapsedMs` ago, given what the sender
/// call may take: it has to have answered before the wallet's deadline for the delivery.
inline bool deliveryCanStillSend(qint64 elapsedMs, int sendBudgetMs)
{
    return elapsedMs + sendBudgetMs < kDeliveryBackstopMs - kDeliveryMarginMs;
}
