#pragma once
#include <string>
#include <vector>

#include "core/Case.hpp"
#include "core/Journal.hpp"
#include "core/Statute.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Chase -- where a request stands, worked out rather than remembered.
//
// ── The thing that had been missing, and why nothing noticed ─────────────────
//
// A request goes out. `apply_filed` moves the case to Requested, the journal
// records the date, `statute_due` can turn that date into a deadline -- and
// until this file existed NOTHING IN THE APP EVER LOOKED AT IT. There was no
// overdue queue, no follow-up, and no state for "they replied and refused".
// delr could file and it could not chase, and chasing is the clerical
// persistence the removal services actually sell.
//
// The reason the gap survived four sessions is worth writing down, because it
// is the whole design of this module:
//
//   **Every other thing this program knows arrived as an EVENT.**
//
// Opened, Checked, Declined, Changed, Filed, Replied -- six kinds, six acts,
// each one a moment when somebody did something and the app wrote it down. The
// caseload is a snapshot of those acts and the journal is the list of them.
// That architecture can express anything that HAPPENS.
//
// Overdue does not happen. Nobody acts. No packet arrives, the broker does not
// move, the user does not click. A number in a table quietly stops being larger
// than today's date, and the only way to find out is to ask. There is no event
// to record, which is exactly why an event-shaped program never recorded one.
//
// ── Therefore: this module STORES NOTHING ───────────────────────────────────
//
// No field is added to `Case` for any of it, and that is a refusal and not an
// omission. A stored "overdue" is a fact with an expiry date -- true when it is
// written on Tuesday, a lie on Wednesday when the reply arrives -- and this
// codebase already knows what happens to a value that two things can set: they
// drift, and the one nobody reads is the one that goes wrong.
//
// So `Chase` is derived, on every repaint, from four things it does not own:
// the case, the history, the statute, and today's date. It is pure. Ask it
// twice on different days and get different answers, which is correct, because
// the answer is about a day.
//
// The clock lives OUTSIDE, same seam as everywhere else: the core does date
// arithmetic and never asks what day it is.
//
// ── Fail closed, applied to the calendar ─────────────────────────────────────
//
// Two refusals carry most of the weight here:
//
//   `Untimed` -- filed, but no statute row covers this user, or the row states
//   no `respond_days`. There is then NO DEADLINE, and the app says so rather
//   than inventing a reasonable-sounding one. A made-up deadline would be the
//   calendar version of the bluff `core/Statute` forbids in a letter, and the
//   user would find out it was fiction at the worst possible moment. It still
//   reports the days elapsed, because "you sent this ninety days ago and
//   Tennessee sets no deadline this app knows about" is both honest and
//   actionable -- and it makes the roster's missing statute rows visible in the
//   product instead of only in a handoff.
//
//   `Contradicted` -- requires a CLEAN sighting after the claim. A wall is not
//   a contradiction: `Indeterminate` is this program failing to see, and no
//   company gets called a liar because a CDN refused our exit address. Same
//   rule that keeps `http-blocked` from ever reading as `removed`, pointed the
//   other way.
//
// ── The sentence this program was built to print ─────────────────────────────
//
// `Contradicted` is the payoff, and it is the first time the app has been able
// to reach it. The pitch has always been that the gap between "the broker says
// gone" and "we fetched the page and it was gone" is the product -- but until
// `Answer::Confirmed` existed there was nowhere to PUT the broker's claim, so
// the gap could be described and never observed. Now the claim is a dated row,
// our sighting is a dated row, and the contradiction is a comparison.
//
// GTK-free and headless-testable, like everything under core/. It reads; it
// writes nothing; it has no pump because there is nothing to persist.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr::core {

// ── Where a request stands ───────────────────────────────────────────────────
// Ordered roughly worst-first, and `chase_queue` relies on nothing about that
// ordering -- urgency is decided explicitly below, because an enum's numbering
// is a bad place to keep a judgment somebody will want to change.
enum class Standing {
    // Nothing has gone out. The ordinary state of a freshly-found listing, and
    // not a problem: discovery is a human task here and so is deciding to ask.
    Unfiled,

    // Filed, a deadline is known, and it has not run out.
    Waiting,

    // Filed, the deadline is known, and it is past with no closing answer.
    // The thing this module exists for.
    Overdue,

    // Filed, and no deadline exists to be past. See the header -- this is a
    // refusal to invent one, not a failure to compute one.
    Untimed,

    // They asked the user to prove who they are. THE BALL IS THE USER'S, and
    // it is a separate standing from Waiting because a clock the user is
    // holding is not a clock a business is running out. Rendering it as an
    // overdue business would send somebody to complain about a letter they had
    // not answered.
    Stalled,

    // They said no. Terminal for the clock and not for the case: see
    // `Status::Refused`.
    Refused,

    // They say it is done and we have not seen the page since. Not a removal
    // and not a problem -- it is a case with a check owed on it, and
    // `apply_replied` has already scheduled that check for today.
    Answered,

    // They say it is done and our own fetch says otherwise, dated, after their
    // letter. The sentence at the top of this file.
    Contradicted,

    // The case is terminal: Removed, Relisted or Abandoned. Nothing to chase.
    Closed
};

const char* standing_name(Standing s);

// True when this standing wants a HUMAN. The queue's whole definition, kept as
// a named predicate rather than a filter written inline at each call site,
// because "does this need me" is the question the cases page asks, the question
// a future `--run-due` will ask, and the question a report will ask -- and
// three copies of it would drift.
//
// `Answered` is deliberately NOT in it. It needs a CHECK, not a person, and
// `apply_replied` already put it in `caseload_due` where the check button
// lives. Counting it in both queues would double-count the same errand and
// teach the user that the chase line is noise.
bool standing_needs_you(Standing s);

// ── One request, on one day ──────────────────────────────────────────────────
// Flat rather than a variant, matching `Case` and `Entry`: fields that do not
// apply to a standing sit at their defaults, and no consumer has to branch on
// the standing to know what shape it is holding.
struct Chase {
    Standing standing = Standing::Unfiled;

    // When the FIRST request went out. From the journal, which is the anchor a
    // statutory deadline runs from -- see `journal_filed_on`.
    //
    // Falls back to `Case::requested` when the journal has no Filed row. That
    // is not a second source of truth: `Case.hpp` already documents the field
    // as the snapshot's copy of the same value, both are write-once, and the
    // fallback recovers exactly the case the app already tolerates -- a filing
    // whose journal line failed to write, which `Shell::record_entry` is
    // explicitly allowed to let happen rather than fail the user's action over.
    std::string filed_on;

    // The deadline in force, or EMPTY when none exists. Empty is a legitimate
    // and common answer; nothing may render it as a date.
    std::string due_on;

    // The deadline in force is the extended one, because they claimed it.
    bool extended = false;

    // Days from today to `due_on`. Negative when it is past. Zero when there is
    // no deadline at all -- callers read `due_on` or the standing to tell that
    // apart from "due today", and `Untimed` never carries a due date.
    int days_left = 0;

    // Days since `filed_on`. Always meaningful once anything has been filed,
    // which is why it is a second field and not a sign convention on the first:
    // `Untimed` has no deadline and still has a duration, and one number
    // meaning two things depending on the standing is a footgun in a struct
    // this many places read.
    int elapsed = 0;

    // The last thing they said, and on what ground when it was a no.
    Answer      answer  = Answer::None;
    Refusal     refusal = Refusal::None;
    std::string answered_on;

    // Which law set the deadline. Empty when none did, and carried so a
    // follow-up can cite the row that was in force rather than whatever the
    // table says after the next content update.
    std::string statute_id;

    // On `Contradicted`: the date of the clean sighting that refutes the
    // claim. The evidence, not the accusation -- a UI that says "they lied"
    // without a date is asking to be believed on the same terms as the broker.
    std::string contradicted_on;
};

// One case, on one day. `law` may be NULL and null is a legitimate answer from
// `statute_for` -- most US states have no consumer deletion right at all -- so
// it is a pointer rather than a reference and the null path is the `Untimed`
// one rather than an error.
Chase chase_for(const Case& c, const Journal& j, const Statute* law,
                const std::string& today);

// A case and where its request stands, together. A pointer INTO the caseload,
// like `caseload_due` returns, so the caller keeps the caseload alive and
// nothing is copied.
struct ChaseRow {
    const Case* c = nullptr;
    Chase       chase;
};

// Every case, in caseload order. The denominator; `chase_tally` runs over it.
std::vector<ChaseRow> chase_all(const Caseload& c, const Journal& j,
                                const Statute* law, const std::string& today);

// Only what wants a person, worst first:
//
//   Contradicted, then Overdue (longest past its deadline first), then Stalled,
//   then Refused; `id` breaks every tie so the output is stable.
//
// The ordering is a judgment and it is written out here rather than left to the
// enum's numbering. Contradicted leads because it is the only entry that is
// evidence of a broker acting in bad faith, and burying that under a stack of
// routine overdue rows would hide the one thing this app is for.
std::vector<ChaseRow> chase_queue(const Caseload& c, const Journal& j,
                                  const Statute* law, const std::string& today);

// Counts by standing, over whatever rows it is handed -- so the same function
// serves a whole-caseload roll-up and a filtered one without deciding which it
// is being given.
struct ChaseTally {
    int unfiled = 0, waiting = 0, overdue = 0, untimed = 0, stalled = 0,
        refused = 0, answered = 0, contradicted = 0, closed = 0;
    int needs_you = 0;   // the sum of the four `standing_needs_you` buckets
    int total     = 0;
};

ChaseTally chase_tally(const std::vector<ChaseRow>& rows);

}  // namespace delr::core
