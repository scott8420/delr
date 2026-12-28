#pragma once
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "core/Case.hpp"
#include "core/PageRules.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Allowance -- how much delr may do without being asked each time.
//
// Every act in this program used to start with a person pressing something.
// That is the right default and the wrong ceiling: a listing needs looking at
// every few weeks forever, and "forever" is the part people give up on. So the
// user may hand some of it over, for a stated time or until they take it back.
//
// ── ONE QUESTION, ONE PLACE ─────────────────────────────────────────────────
// `allowance_may(grant, act, now)` is the only thing that turns a grant into a
// yes. Anything delr does unprompted asks it immediately before acting, never
// once at startup, because a grant can run out while the window is open.
//
// ── FAIL CLOSED ─────────────────────────────────────────────────────────────
// Every doubtful reading is a no: a missing file, a file that will not parse, a
// grant with no end that does not SAY it has no end, an end further out than
// the app offers, a clock standing before the moment of granting. The cost of a
// wrong no is one click. The cost of a wrong yes is traffic nobody agreed to.
//
// ── THE FIRST REQUEST IS NOT ON THE SCALE ────────────────────────────────────
// The first email gives a company the user's name and reply address, which
// cannot be taken back, so a person approves each one. No reach covers it, by
// Scott's decision of 2026-12-28, and there is no value here to add it with.
//
// ── A GRANT CANNOT RUN AHEAD OF THE PROGRAM ─────────────────────────────────
// An act that is not built is never allowed, and a reach that includes one
// cannot be saved. Otherwise a user could tick a box that does nothing, and
// find out what it meant on the day an update made it real.
//
// ── WHAT A GRANT DOES NOT TOUCH ─────────────────────────────────────────────
// It answers "may delr start this itself" and nothing else. The tunnel check
// still runs before anything leaves and still refuses. What counts as removed is unchanged.
//
// Pure: no clock (the caller passes `now_s`), no GTK, no network.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr::core {

// Ordered: each reach includes everything before it.
enum class Reach {
    Ask,       // nothing unprompted. The default, and what every doubt becomes
    Watch,     // look again at listings that have come due
    FollowUp   // and send follow-ups where delr sent the first request
};

// The things delr might do unprompted.
enum class Act { Recheck, SendFollowUp };

const char* reach_name(Reach r);
Reach       reach_from(const std::string& s);   // unknown -> Ask

// True when this version of delr has code that performs the act.
bool act_built(Act a);
// True when everything the reach adds is built, i.e. it may be offered.
bool reach_built(Reach r);

struct Allowance {
    Reach reach = Reach::Ask;

    // Wall-clock unix seconds, unlike the dates elsewhere in the core: "a day"
    // granted at nine in the evening should not run out three hours later.
    std::int64_t granted_at = 0;
    std::int64_t until      = 0;

    // No end date. Its own field and not `until == 0`, so that a file which
    // lost its end date does not turn into permission that never ends.
    bool standing = false;
};

// The longest timed grant that will be honoured. Longer than anything offered,
// so it only ever catches a damaged or hand-edited file.
constexpr std::int64_t kAllowanceMaxSeconds = 366LL * 24 * 60 * 60;

// `days <= 0` makes a standing grant. Ask is always the empty grant.
Allowance allowance_grant(Reach r, int days, std::int64_t now_s);

// Is there a live grant of anything at all.
bool allowance_in_force(const Allowance& a, std::int64_t now_s);

// THE question. See the header.
bool allowance_may(const Allowance& a, Act act, std::int64_t now_s);

// Had an end and has passed it, so the window can say "ran out" rather than
// looking as though nothing was ever granted.
bool allowance_expired(const Allowance& a, std::int64_t now_s);

// The next listing delr should look at unprompted, or null.
//
// Narrower than `caseload_due`, because a person pressing Check has decided the
// visit is worth it and here nobody has. Left for the person:
//   - no page rule, or one with no listing page behind it: the broker would log
//     a visit and delr could not read what came back
//   - a rule that needs the user's details when the profile has none: same
//   - anything in `tried`, which the caller empties each day, so a listing that
//     stays due cannot be fetched over and over
const Case* allowance_next_recheck(const Allowance& a, const Caseload& c,
                                   const PageRules& rules, bool have_needles,
                                   const std::set<std::string>& tried,
                                   const std::string& today, std::int64_t now_s);

// Due, but for the reasons above not something delr will fetch by itself.
int allowance_left_for_you(const Caseload& c, const PageRules& rules,
                           bool have_needles, const std::string& today);

// ── Pump ─────────────────────────────────────────────────────────────────────
// A missing file is the default grant, which allows nothing. So is a damaged
// one, with `*error` set. Save refuses a reach that is not built.
Allowance allowance_load(const std::string& file, std::string* error = nullptr);
bool      allowance_save(const std::string& file, const Allowance& a);

}  // namespace delr::core
