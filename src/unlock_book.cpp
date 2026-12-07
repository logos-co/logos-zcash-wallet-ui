#include "unlock_book.h"

UnlockBook::Answers UnlockBook::take(const std::string &dispatch, const std::string &wallet,
                                     const std::string &openWallet, const std::string &job,
                                     const std::string &jobWallet, std::int64_t now) {
    if (wallet.empty()) return {{dispatch, false, "bad_request", "names no wallet"}};
    if (!openWallet.empty()) {
        const bool mine = openWallet == wallet;
        return {{dispatch, mine, mine ? "" : "failed", mine ? "finds the wallet open" : "finds another wallet open"}};
    }
    // The open in flight is for this wallet: its outcome answers this request too.
    if (!job.empty() && jobWallet == wallet) {
        Answers out = dropJob(job);
        m_job = job;
        m_onJob.push_back({dispatch, wallet, now});
        return out;
    }
    // The newer ask waits for the person; the one on screen ends. Those waiting on a job stay.
    Answers out = dropShown("cancelled", "superseded");
    m_shown = {dispatch, wallet, now};
    return out;
}

UnlockBook::Answers UnlockBook::openSent(const std::string &wallet, const std::string &job,
                                         const std::string &refusal) {
    if (m_shown.dispatch.empty() || m_shown.wallet != wallet) return {};
    if (job.empty()) return dropShown("failed", refusal);
    Answers out = dropJob(job);
    m_job = job;
    m_onJob.push_back(m_shown);
    m_shown = {};
    return out;
}

UnlockBook::Answers UnlockBook::jobSettled(const std::string &job, bool done, const std::string &openedWallet,
                                           const std::string &state) {
    if (m_job.empty() || job != m_job) return {};
    Answers out;
    for (const Request &r : m_onJob) {
        const bool ok = done && openedWallet == r.wallet;
        out.push_back({r.dispatch, ok, ok ? "" : "failed",
                       ok ? "opened" : done ? "a different wallet was opened" : "the open " + state});
    }
    m_onJob.clear();
    m_job.clear();
    return out;
}

UnlockBook::Answers UnlockBook::dismiss(const std::string &dispatch) {
    if (dispatch.empty() || dispatch != m_shown.dispatch) return {};
    return dropShown("cancelled", "dismissed");
}

bool UnlockBook::expire(std::int64_t now, std::int64_t deadlineMs) {
    if (m_shown.dispatch.empty() || now < m_shown.since + deadlineMs) return false;
    m_shown = {};
    return true;
}

UnlockBook::Answers UnlockBook::closeAll(const std::string &why) {
    Answers out = dropShown("cancelled", why);
    for (const Request &r : m_onJob) out.push_back({r.dispatch, false, "cancelled", why});
    m_onJob.clear();
    m_job.clear();
    return out;
}

std::size_t UnlockBook::forget() {
    const std::size_t dropped = (m_shown.dispatch.empty() ? 0 : 1) + m_onJob.size();
    m_shown = {};
    m_onJob.clear();
    m_job.clear();
    return dropped;
}

// One open runs at a time: requests on another job than `job` lost it, and fail.
UnlockBook::Answers UnlockBook::dropJob(const std::string &job) {
    if (m_job.empty() || m_job == job) return {};
    Answers out;
    for (const Request &r : m_onJob) out.push_back({r.dispatch, false, "failed", "the open it waited on was lost"});
    m_onJob.clear();
    m_job.clear();
    return out;
}

UnlockBook::Answers UnlockBook::dropShown(const std::string &error, const std::string &why) {
    if (m_shown.dispatch.empty()) return {};
    Answers out{{m_shown.dispatch, false, error, why}};
    m_shown = {};
    return out;
}
