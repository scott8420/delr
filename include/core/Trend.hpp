#pragma once
#include <string>
#include <vector>

#include "core/Case.hpp"
#include "core/Journal.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Trend -- is it working? Exposure measured over time.
//
// `core/Case` says where each listing stands and `core/Chase` says where each
// request stands. Neither says whether the whole pile is shrinking, which is
// what Scott asked delr to do: reduce the offenses to a trickle. This module
// answers three questions: how many sites list you now, how many are new, and
// how long one takes to come down.
//
// Stores nothing, like Chase. Everything is derived from the caseload, the
// journal and a date, so there is no counter to drift from the evidence.
//
// ── Which way the doubt falls ────────────────────────────────────────────────
// A number that goes DOWN is the good news here, so every doubt counts UP:
//
//   - A check that hit a wall leaves the listing counted as listed.
//   - One clean absence is not a removal. It still counts, until the second.
//   - A broker's claim is not a removal, whatever the case's status says.
//   - A case you abandoned still counts. Giving up on a listing did not take
//     it down, and a chart that fell when you gave up would reward it.
//   - A relisted case with no successor to carry it still counts.
//
// ── What "new" can honestly mean ─────────────────────────────────────────────
// delr does not search brokers, so the day a listing enters the caseload is
// the day YOU FOUND it, not the day it went up. A week spent looking makes the
// count climb with nothing having got worse. A RETURN is different: delr saw it
// gone and then saw it back. The two are counted apart, and only the second is
// evidence that a broker did something.
//
// No url, note or profile term is read here, and ids are all that comes out.
// GTK-free and headless-testable.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr::core {

// What the count for one listing rests on.
enum class Footing {
    Seen,       // our last clean look found it there
    Unchecked,  // you found it; delr has never had a clean look
    Fading,     // our last clean look did not find it, and once is not enough
    Claimed,    // marked removed on somebody's word, not on our own fetch
    Dropped,    // you stopped chasing it; nobody saw it go
    Down,       // delr read it as gone, off fetches or off pages you pasted
    Replaced    // came back; its successor carries the count
};

const char* footing_name(Footing f);

// True for every footing that counts as listed: all but Down and Replaced.
bool footing_is_listed(Footing f);

// ── One listing's life ───────────────────────────────────────────────────────
struct Span {
    std::string case_id;
    std::string broker_id;
    Footing     footing  = Footing::Unchecked;
    bool        returned = false;   // it replaced a case that had come down

    // The last attempt could not see the page, whatever the footing.
    bool blind = false;

    std::string found_on;     // empty when no usable date exists
    std::string filed_on;     // first request, or empty
    // First of the unbroken clean absences behind the removal. This is the
    // date a duration is measured to: waiting for the second look is delr's
    // schedule, not the broker's delay.
    std::string gone_on;
    // When delr believed it, which is when it leaves the count. The history
    // uses this one so that a month already printed does not change later.
    std::string down_on;
    std::string replaced_on;  // when the successor opened

    // Down, and at least one of the absences behind it came off a pasted page.
    // It leaves the count, because delr did the reading, and it is said aloud,
    // because delr did not do the fetching.
    bool pasted = false;

    // Down, and the journal has no row saying when. Counted as down today and
    // left out of all history, because `last_verified` moves with every recheck
    // and would make one old removal look recent forever.
    bool undated = false;

    // -1 when it does not apply. From request to first seen gone; and, for a
    // listing still up after being asked, from request to today.
    int days_to_down = -1;
    int days_waiting = -1;
};

// ── One calendar month ───────────────────────────────────────────────────────
struct Month {
    std::string label;      // "YYYY-MM"
    bool partial  = false;  // still running
    int  listed   = 0;      // at the end of it, or today when partial
    int  sites    = 0;      // the same, counting each broker once
    int  found    = 0;
    int  returned = 0;
    int  down     = 0;      // delr read it as gone
};

enum class Direction {
    TooNew,   // less history than the window; no comparison is possible
    Falling,
    Steady,
    Rising
};

const char* direction_name(Direction d);

struct Trend {
    // Now. `listed` is the sum of the five listed footings.
    int listed = 0, sites = 0;
    int seen = 0, unchecked = 0, fading = 0, claimed = 0, dropped = 0;
    int blind   = 0;   // of `listed`: the last attempt could not see
    int down    = 0;   // gone, and still gone as far as we know
    int pasted  = 0;   // of `down`: rests partly on pages you pasted
    int undated = 0;   // of `down`: no date, so not in the history

    // The last `window_days`, today included, against the count before them.
    int window_days = 30;
    int found = 0, returned = 0, came_down = 0;
    int listed_before = 0;
    Direction direction = Direction::TooNew;

    // How long. `timed` removals had a request before them; the others came
    // down unasked and would flatter the figure. `waiting` is printed beside
    // the median because a median of removals alone leaves out every listing
    // that never came down.
    int timed = 0, median_days = 0, fastest_days = 0, slowest_days = 0;
    int waiting = 0, longest_wait = 0;

    std::vector<Month> months;  // oldest first
    std::vector<Span>  spans;   // caseload order
};

// `max_months` bounds the table, most recent kept. An invalid `today` yields
// the present counts and no history.
Trend trend_for(const Caseload& c, const Journal& j, const std::string& today,
                int max_months = 12);

// ── Saying it ────────────────────────────────────────────────────────────────
// Sentences live here so the checks can hold them to the rules above.

// "11 sites list you (12 listings)."
std::string trend_headline(const Trend& t);

// What that rests on, the change, and the time taken. One fact per line.
std::vector<std::string> trend_details(const Trend& t);

// One listing, without naming it: the caller has the roster and adds the name.
std::string span_text(const Span& s);

}  // namespace delr::core
