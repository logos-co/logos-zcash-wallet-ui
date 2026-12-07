// The zcash.wallet.unlock requests the backend holds (src/unlock_book.h), without Qt or Basecamp.
// Built and run by `nix build .#checks.<system>.unlock-book`.
#include "unlock_book.h"

#include <cstdio>
#include <string>

static int failures = 0;
#define EXPECT(cond)                                                              \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

using A = UnlockBook::Answers;

static bool answered(const A &a, const std::string &dispatch, bool ok, const std::string &error) {
    for (const auto &x : a)
        if (x.dispatch == dispatch) return x.ok == ok && x.error == error;
    return false;
}

// A second request supersedes the one on screen, but not one whose open is already running: that
// one hears how the open went.
static void a_newer_ask_leaves_an_open_in_flight_alone() {
    UnlockBook b;
    EXPECT(b.take("a", "savings", "", "", "", 0).empty());
    EXPECT(b.openSent("savings", "job1", "").empty());
    EXPECT(b.shownDispatch().empty());
    A got = b.take("b", "travel", "", "job1", "savings", 1);
    EXPECT(got.empty());  // a is not cancelled
    EXPECT(b.shownDispatch() == "b");
    got = b.jobSettled("job1", true, "savings", "done");
    EXPECT(got.size() == 1 && answered(got, "a", true, ""));
    EXPECT(b.shownDispatch() == "b");  // b still waits for the person
}

// A request for the wallet whose open is already running is answered by that open.
static void an_ask_for_the_wallet_being_opened_joins_its_open() {
    UnlockBook b;
    A got = b.take("a", "savings", "", "job7", "savings", 0);
    EXPECT(got.empty() && b.shownDispatch().empty() && b.job() == "job7");
    got = b.jobSettled("job7", true, "savings", "done");
    EXPECT(answered(got, "a", true, ""));
    // And with an earlier request waiting on the same open: both hear it.
    b.take("c", "savings", "", "", "", 0);
    b.openSent("savings", "job8", "");
    b.take("d", "savings", "", "job8", "savings", 1);
    got = b.jobSettled("job8", false, "", "failed");
    EXPECT(got.size() == 2 && answered(got, "c", false, "failed") && answered(got, "d", false, "failed"));
}

// An open refused at once, say while another wallet job runs, answers the request it was for.
static void an_open_refused_at_once_answers_its_request() {
    UnlockBook b;
    b.take("a", "savings", "", "", "", 0);
    A got = b.openSent("savings", "", "another wallet job is still running");
    EXPECT(answered(got, "a", false, "failed"));
    EXPECT(b.shownDispatch().empty());
    // An open for another wallet leaves the request waiting.
    b.take("b", "savings", "", "", "", 0);
    EXPECT(b.openSent("travel", "job2", "").empty() && b.shownDispatch() == "b");
}

// Closing the sheet answers the request it showed, and no other.
static void a_late_dismiss_leaves_a_newer_request() {
    UnlockBook b;
    b.take("a", "savings", "", "", "", 0);
    A got = b.take("b", "travel", "", "", "", 1);
    EXPECT(answered(got, "a", false, "cancelled"));
    EXPECT(b.dismiss("a").empty());  // the sheet's close for a arrives after b
    EXPECT(b.shownDispatch() == "b");
    got = b.dismiss("b");
    EXPECT(answered(got, "b", false, "cancelled") && b.shownDispatch().empty());
    EXPECT(b.dismiss("").empty());
}

// intents_module gives up on a delivery after ten minutes; the request leaves the screen then.
static void a_request_expires_at_the_brokers_deadline() {
    UnlockBook b;
    b.take("a", "savings", "", "", "", 1000);
    EXPECT(b.shownDeadline() == 1000 + UnlockBook::kBrokerDeadlineMs);
    // A wake before the deadline drops nothing, and the deadline the backend waits for again stays.
    EXPECT(!b.expire(1000 + UnlockBook::kBrokerDeadlineMs - 1));
    EXPECT(b.shownDispatch() == "a");
    EXPECT(b.shownDeadline() == 1000 + UnlockBook::kBrokerDeadlineMs);
    EXPECT(b.expire(1000 + UnlockBook::kBrokerDeadlineMs));
    EXPECT(b.shownDispatch().empty() && b.shownDeadline() == 0);
    EXPECT(!b.expire(1000 + 2 * UnlockBook::kBrokerDeadlineMs));
}

// Answered at once: no wallet named, or a wallet already open.
static void answered_at_once() {
    UnlockBook b;
    EXPECT(answered(b.take("a", "", "", "", "", 0), "a", false, "bad_request"));
    EXPECT(answered(b.take("b", "savings", "savings", "", "", 0), "b", true, ""));
    EXPECT(answered(b.take("c", "savings", "travel", "", "", 0), "c", false, "failed"));
    EXPECT(b.shownDispatch().empty());
}

// Requests left on a job that is gone fail when another open starts.
static void requests_on_a_lost_job_fail() {
    UnlockBook b;
    b.take("a", "savings", "", "", "", 0);
    b.openSent("savings", "job1", "");
    b.take("b", "travel", "", "", "", 1);
    A got = b.openSent("travel", "job2", "");
    EXPECT(answered(got, "a", false, "failed") && b.job() == "job2");
    EXPECT(b.jobSettled("job1", true, "savings", "done").empty());
}

// The app closes: the request on screen and those waiting on an open are all answered cancelled,
// once, and nothing is left.
static void closing_answers_every_request_it_holds() {
    UnlockBook b;
    EXPECT(b.take("a", "savings", "", "", "", 0).empty());
    EXPECT(b.openSent("savings", "job1", "").empty());
    EXPECT(b.take("b", "savings", "", "job1", "savings", 1).empty());  // joins the open
    EXPECT(b.take("c", "travel", "", "job1", "savings", 2).empty());   // on screen
    A got = b.closeAll("the app closed");
    EXPECT(got.size() == 3);
    EXPECT(answered(got, "a", false, "cancelled"));
    EXPECT(answered(got, "b", false, "cancelled"));
    EXPECT(answered(got, "c", false, "cancelled"));
    EXPECT(b.shownDispatch().empty() && b.job().empty());
    EXPECT(b.jobSettled("job1", true, "savings", "done").empty());  // nobody is answered twice
    EXPECT(b.closeAll("again").empty());
}

// intents_module started over: its requests went with it, so nothing is answered, and nothing is
// held.
static void a_restart_drops_every_request_unanswered() {
    UnlockBook b;
    EXPECT(b.take("a", "savings", "", "", "", 0).empty());
    EXPECT(b.openSent("savings", "job1", "").empty());
    EXPECT(b.take("b", "travel", "", "job1", "savings", 1).empty());
    EXPECT(b.forget() == 2);
    EXPECT(b.forget() == 0);
    EXPECT(b.shownDispatch().empty() && b.job().empty() && b.shownDeadline() == 0);
    EXPECT(b.jobSettled("job1", true, "savings", "done").empty());
}

int main() {
    a_newer_ask_leaves_an_open_in_flight_alone();
    an_ask_for_the_wallet_being_opened_joins_its_open();
    an_open_refused_at_once_answers_its_request();
    a_late_dismiss_leaves_a_newer_request();
    a_request_expires_at_the_brokers_deadline();
    answered_at_once();
    requests_on_a_lost_job_fail();
    closing_answers_every_request_it_holds();
    a_restart_drops_every_request_unanswered();
    if (failures) {
        std::fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    std::printf("unlock book: all passed\n");
    return 0;
}
