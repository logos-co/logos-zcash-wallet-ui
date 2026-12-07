// What intents_module's replies to this app's own asks mean (src/intent_replies.h), without Qt or
// Basecamp. Built and run by `nix build .#checks.<system>.intent-replies`.
#include "intent_replies.h"

#include <cstdio>

static int failures = 0;
#define EXPECT(cond)                                                              \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

// Asked twice before the first reply: the second replaced the first, and the first's reply comes
// after. Taken, it is withdrawn, not dropped; the second waits as usual.
static void two_asks_before_the_first_reply() {
    EXPECT(requestReply(1, 2, true, true, true) == RequestReply::Withdraw);
    EXPECT(requestReply(2, 2, true, true, true) == RequestReply::Waiting);
    // In the other order too.
    EXPECT(requestReply(2, 2, true, true, true) == RequestReply::Waiting);
    EXPECT(requestReply(1, 2, true, true, true) == RequestReply::Withdraw);
}

// A replaced ask intents_module did not take leaves nothing to withdraw.
static void a_replaced_ask_not_taken_is_ignored() {
    EXPECT(requestReply(1, 2, false, false, false) == RequestReply::Ignore);
    EXPECT(requestReply(1, 2, true, false, false) == RequestReply::Ignore);
    EXPECT(requestReply(1, 2, true, true, false) == RequestReply::Ignore);
}

// The newest ask ends when intents_module refuses it, gives no handle, or the call gets no reply.
static void the_newest_ask_ends_unless_taken() {
    EXPECT(requestReply(3, 3, true, false, false) == RequestReply::Ended);
    EXPECT(requestReply(3, 3, true, true, false) == RequestReply::Ended);
    EXPECT(requestReply(3, 3, false, false, false) == RequestReply::Ended);
}

// A result read that gets no reply is read again, and the last one ends the ask.
static void a_lost_result_read_is_read_again() {
    EXPECT(resultReply(false, false, "", 1, 3) == ResultReply::ReadAgain);
    EXPECT(resultReply(false, false, "", 2, 3) == ResultReply::ReadAgain);
    EXPECT(resultReply(false, false, "", 3, 3) == ResultReply::Failed);
}

// A reply that is no result ends the ask: intents_module forgot the handle when it started over,
// or answered with a state it does not send.
static void a_reply_that_is_no_result_ends_the_ask() {
    EXPECT(resultReply(true, false, "", 1, 3) == ResultReply::Failed);  // {"ok":false,"error":"unknown_handle"}
    EXPECT(resultReply(true, true, "", 1, 3) == ResultReply::Failed);
    EXPECT(resultReply(true, true, "lost", 1, 3) == ResultReply::Failed);
}

// Asked twice, then closed before either reply: the close waits for both, whichever comes first,
// so the replaced one is withdrawn too.
static void the_close_waits_for_every_reply_still_to_come() {
    Asking a;
    a.sent(1);
    a.sent(2);
    EXPECT(a.close() == 2);
    EXPECT(a.replied(2));
    EXPECT(a.any());
    EXPECT(a.replied(1));
    EXPECT(!a.any());
}

// A reply that came before the close isn't waited for, and none is counted twice.
static void a_reply_before_the_close_is_not_waited_for() {
    Asking a;
    a.sent(1);
    EXPECT(!a.replied(1));
    a.sent(2);
    EXPECT(a.close() == 1);
    EXPECT(a.replied(2));
    EXPECT(!a.replied(2));
    EXPECT(a.close() == 0);
}

// Only an ask whose reply hasn't come is waiting, replaced or not.
static void waiting_is_per_ask() {
    Asking a;
    EXPECT(!a.waiting(1));
    a.sent(1);
    a.sent(2);
    EXPECT(a.waiting(1) && a.waiting(2));
    a.replied(2);
    EXPECT(a.waiting(1) && !a.waiting(2));
}

static void pending_and_settled() {
    EXPECT(resultReply(true, true, "pending", 1, 3) == ResultReply::Pending);
    EXPECT(resultReply(true, true, "settled", 1, 3) == ResultReply::Settled);
    EXPECT(resultReply(true, true, "settled", 3, 3) == ResultReply::Settled);
}

int main() {
    two_asks_before_the_first_reply();
    a_replaced_ask_not_taken_is_ignored();
    the_newest_ask_ends_unless_taken();
    a_lost_result_read_is_read_again();
    a_reply_that_is_no_result_ends_the_ask();
    pending_and_settled();
    the_close_waits_for_every_reply_still_to_come();
    a_reply_before_the_close_is_not_waited_for();
    waiting_is_per_ask();
    if (failures) {
        std::fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    std::printf("intent replies: all passed\n");
    return 0;
}
