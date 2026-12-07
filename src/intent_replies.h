#pragma once

#include <set>
#include <string>

// What intents_module's replies to this app's own asks (tor.manage, zcash.node.configure) mean.
// Plain C++, so tests/intent_replies_test.cpp checks it alone; the backend makes the calls.

// request()'s reply to ask number `n`, when `newest` is the latest ask for that intent.
// `answered`: the call got a reply; `ok`, `hasHandle`: intents_module took the request.
enum class RequestReply {
    Waiting,   // the newest ask, taken: wait for it to settle
    Ended,     // the newest ask, refused or unanswered: it ends now
    Withdraw,  // a replaced ask intents_module took: nobody waits for it, so it is withdrawn
    Ignore,    // a replaced ask intents_module did not take
};

inline RequestReply requestReply(int n, int newest, bool answered, bool ok, bool hasHandle) {
    const bool taken = answered && ok && hasHandle;
    if (n != newest) return taken ? RequestReply::Withdraw : RequestReply::Ignore;
    return taken ? RequestReply::Waiting : RequestReply::Ended;
}

// result()'s reply, from the `attempt`th read of `attempts`. `state`: pending or settled.
enum class ResultReply {
    Pending,    // not settled yet: the settled event reads it again
    Settled,    // the provider's answer is in the reply
    ReadAgain,  // no reply: read again
    Failed,     // no reply after the last read, or one that is no result (unknown_handle once
                // intents_module started over, or a state it does not send): the ask ends
};

inline ResultReply resultReply(bool answered, bool ok, const std::string &state, int attempt, int attempts) {
    if (!answered) return attempt < attempts ? ResultReply::ReadAgain : ResultReply::Failed;
    if (!ok) return ResultReply::Failed;
    if (state == "settled") return ResultReply::Settled;
    if (state == "pending") return ResultReply::Pending;
    return ResultReply::Failed;
}

// One intent's request() calls still waiting for their replies, the newest and those a newer ask
// replaced alike, and which of them the app's close waits for: a reply intents_module took is
// withdrawn, so the close lasts until each has come.
class Asking {
public:
    void sent(int n) { m_sent.insert(n); }
    // The app closes: it waits for every reply still to come. Returns how many.
    int close() {
        m_awaited = m_sent;
        return int(m_awaited.size());
    }
    // request()'s reply to `n` came: true when the close waits for it.
    bool replied(int n) {
        m_sent.erase(n);
        return m_awaited.erase(n) > 0;
    }
    bool any() const { return !m_sent.empty(); }
    // Ask `n`'s reply is still to come.
    bool waiting(int n) const { return m_sent.count(n) > 0; }

private:
    std::set<int> m_sent;
    std::set<int> m_awaited;
};
