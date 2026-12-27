#include "core/Chase.hpp"

#include <algorithm>

namespace delr::core {

const char* standing_name(Standing s) {
    switch (s) {
        case Standing::Unfiled:      return "unfiled";
        case Standing::Waiting:      return "waiting";
        case Standing::Overdue:      return "overdue";
        case Standing::Untimed:      return "untimed";
        case Standing::Stalled:      return "stalled";
        case Standing::Refused:      return "refused";
        case Standing::Answered:     return "answered";
        case Standing::Contradicted: return "contradicted";
        case Standing::Closed:       return "closed";
    }
    return "unfiled";
}

bool standing_needs_you(Standing s) {
    switch (s) {
        case Standing::Contradicted:
        case Standing::Overdue:
        case Standing::Stalled:
        case Standing::Refused:
            return true;
        default:
            return false;
    }
}

// ── The one judgment ─────────────────────────────────────────────────────────

Chase chase_for(const Case& c, const Journal& j, const Statute* law,
                const std::string& today) {
    Chase out;

    // Terminal first. A removed, relisted or abandoned case has no request
    // outstanding whatever its correspondence says, and putting one in a
    // follow-up queue would be the app chasing something it already closed.
    if (c.status == Status::Removed || c.status == Status::Relisted ||
        c.status == Status::Abandoned) {
        out.standing = Standing::Closed;
        return out;
    }

    // The anchor. Journal first -- it is the record a deadline is measured
    // from -- with the case's own copy as the fallback for the one case the app
    // deliberately tolerates: a filing whose journal line did not write.
    out.filed_on = journal_filed_on(j, c.id);
    if (out.filed_on.empty()) out.filed_on = c.requested;

    if (!date_valid(out.filed_on)) {
        // Nothing has been asked, so there is nothing to chase. A case sitting
        // at Requested with no usable date is a broken row rather than an
        // overdue one, and `caseload_validate` is where that gets said; here it
        // reads as unfiled, which is the safe direction -- it produces no
        // deadline and accuses nobody.
        out.standing = Standing::Unfiled;
        out.filed_on.clear();
        return out;
    }

    if (date_valid(today)) out.elapsed = date_days_between(out.filed_on, today);

    // What they last said. `apply_replied` throws most of a reply away on
    // purpose, so this comes off the history and not off the case.
    if (const Entry* r = journal_last_reply(j, c.id)) {
        out.answer      = r->answer;
        out.refusal     = r->refusal;
        out.answered_on = r->date;
    }

    // ── The two answers that close the clock ────────────────────────────────
    switch (out.answer) {
        case Answer::Confirmed: {
            // The payoff. They said it was gone; did we look, and was it there?
            //
            // `Outcome::Listed` and nothing else. A wall after the claim is not
            // a contradiction -- it is us failing to see -- and the same
            // discipline that keeps `http-blocked` from reading as `removed`
            // keeps it from reading as a lie.
            const Entry* seen =
                journal_checked_after(j, c.id, out.answered_on, Outcome::Listed);
            if (seen) {
                out.standing        = Standing::Contradicted;
                out.contradicted_on = seen->date;
            } else {
                out.standing = Standing::Answered;
            }
            return out;
        }

        case Answer::Refused:
            out.standing = Standing::Refused;
            return out;

        case Answer::Verification:
            // Theirs became ours. Not overdue, because nobody is late but the
            // person reading this screen.
            out.standing = Standing::Stalled;
            return out;

        case Answer::None:
        case Answer::Acknowledged:
        case Answer::Extended:
            // None of the three is an answer. Fall through to the clock.
            break;
    }

    // ── The clock ────────────────────────────────────────────────────────────
    // No row, or a row that states no deadline, means there IS no deadline. Say
    // that; do not invent one. See the header.
    if (!law || law->respond_days <= 0) {
        out.standing = Standing::Untimed;
        return out;
    }

    out.statute_id = law->id;
    // Sticky, and read over the whole history rather than off the last reply:
    // an extension claimed in April is still in force when they acknowledge
    // again in May.
    out.extended = journal_extension_claimed(j, c.id);
    out.due_on   = out.extended ? statute_due_extended(*law, out.filed_on)
                                : statute_due(*law, out.filed_on);

    if (out.due_on.empty()) {
        // The row had a number and the arithmetic still could not produce a
        // date. Nothing may render a deadline it does not have.
        out.statute_id.clear();
        out.extended  = false;
        out.standing  = Standing::Untimed;
        return out;
    }

    if (!date_valid(today)) {
        // No clock, so no verdict about one. Waiting is the honest reading: a
        // deadline exists and we cannot say whether it has passed, and guessing
        // `Overdue` would accuse somebody on the strength of a broken argument.
        out.standing = Standing::Waiting;
        return out;
    }

    out.days_left = date_days_between(today, out.due_on);
    // Due today is still waiting. They have the day.
    out.standing = (out.days_left < 0) ? Standing::Overdue : Standing::Waiting;
    return out;
}

// ── Over the caseload ────────────────────────────────────────────────────────

std::vector<ChaseRow> chase_all(const Caseload& c, const Journal& j,
                                const Statute* law, const std::string& today) {
    std::vector<ChaseRow> out;
    out.reserve(c.size());
    for (const auto& k : c) out.push_back(ChaseRow{&k, chase_for(k, j, law, today)});
    return out;
}

namespace {
// Lower sorts first. Written out rather than taken from the enum's numbering,
// because urgency is a judgment somebody will want to change and an enum's
// order is a bad place to keep one.
int urgency(Standing s) {
    switch (s) {
        case Standing::Contradicted: return 0;
        case Standing::Overdue:      return 1;
        case Standing::Stalled:      return 2;
        case Standing::Refused:      return 3;
        default:                     return 4;
    }
}
}  // namespace

std::vector<ChaseRow> chase_queue(const Caseload& c, const Journal& j,
                                  const Statute* law, const std::string& today) {
    std::vector<ChaseRow> out;
    for (auto& row : chase_all(c, j, law, today))
        if (standing_needs_you(row.chase.standing)) out.push_back(row);

    std::sort(out.begin(), out.end(), [](const ChaseRow& a, const ChaseRow& b) {
        const int ua = urgency(a.chase.standing), ub = urgency(b.chase.standing);
        if (ua != ub) return ua < ub;
        // Within Overdue, longest past its deadline leads. `days_left` is
        // negative there, so ascending is most-overdue-first. Harmless on the
        // other three, where it is zero.
        if (a.chase.days_left != b.chase.days_left)
            return a.chase.days_left < b.chase.days_left;
        // And the id, so the same caseload always prints in the same order.
        return a.c->id < b.c->id;
    });
    return out;
}

ChaseTally chase_tally(const std::vector<ChaseRow>& rows) {
    ChaseTally t;
    for (const auto& r : rows) {
        ++t.total;
        switch (r.chase.standing) {
            case Standing::Unfiled:      ++t.unfiled;      break;
            case Standing::Waiting:      ++t.waiting;      break;
            case Standing::Overdue:      ++t.overdue;      break;
            case Standing::Untimed:      ++t.untimed;      break;
            case Standing::Stalled:      ++t.stalled;      break;
            case Standing::Refused:      ++t.refused;      break;
            case Standing::Answered:     ++t.answered;     break;
            case Standing::Contradicted: ++t.contradicted; break;
            case Standing::Closed:       ++t.closed;       break;
        }
        if (standing_needs_you(r.chase.standing)) ++t.needs_you;
    }
    return t;
}

}  // namespace delr::core
