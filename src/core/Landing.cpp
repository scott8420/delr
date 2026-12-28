#include "core/Landing.hpp"

#include "core/Egress.hpp"
#include "core/Intake.hpp"

namespace delr::core {

Landing land_check(Caseload& c, const std::string& case_id, bool ours,
                   PageVerdict page, const std::string& today, int recheck_days,
                   bool unattended) {
    Landing out;

    // By id, never by a remembered index: the caseload may have been reloaded
    // while the fetch was out.
    std::size_t at = c.size();
    for (std::size_t i = 0; i < c.size(); ++i)
        if (c[i].id == case_id) { at = i; break; }
    if (at == c.size()) return out;
    out.found = true;

    // The standing before anything moves it. A transition needs both ends.
    const Status was = c[at].status;

    if (ours) {
        // Our outage is not evidence about the listing: the failure streak is
        // left alone and it comes back tomorrow.
        c[at] = apply_egress_refusal(c[at], today);
        out.entries.push_back(entry_declined(c[at], c[at].reason, today));
    } else {
        c[at] = apply_page_verdict(c[at], page, today, recheck_days);
        out.entries.push_back(entry_checked(c[at], today));
    }
    out.entries.back().unattended = unattended;

    out.promotion = promotion_for(c[at]);
    if (out.promotion == Promotion::Removed) {
        c[at] = apply_promotion(c[at]);
        out.entries.push_back(entry_changed(c[at], was, c[at].status, today));
    } else if (out.promotion == Promotion::Returned) {
        // Two caseload rows and one journal line about them: a relist is a
        // single event, and `other_id` keeps it from being counted twice.
        std::string fresh_id;
        if (caseload_record_return(c, case_id, today, recheck_days, &fresh_id)) {
            out.successor_id = fresh_id;
            if (const Case* closed = caseload_find(c, case_id))
                out.entries.push_back(
                    entry_changed(*closed, was, Status::Relisted, today, fresh_id));
            // The successor's history starts here, so its first line is not a
            // check against a case the file never saw opened.
            if (const Case* fresh = caseload_find(c, fresh_id))
                out.entries.push_back(entry_opened(*fresh, today));
        }
    }
    return out;
}

}  // namespace delr::core
