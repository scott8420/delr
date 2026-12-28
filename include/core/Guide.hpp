#pragma once
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Guide -- what the app says about ITSELF.
//
// s20 opened with Scott looking at the app for the first time since s14 and
// reporting that it "runs vertically and blurs together". That is a true
// observation about a real defect, and the defect is not a layout mistake --
// it is an accumulation. Every session from s11 on fixed a "I don't understand
// what is going on" report by adding a paragraph to the TOP of a page, each
// one correct in isolation, and five correct paragraphs stacked in a column is
// how a window stops having a shape.
//
// The text was never the problem. It had nowhere to live but in front of the
// work.
//
// THE RULE THIS MODULE EXISTS TO ENFORCE
// --------------------------------------
// `guide_for` takes a Topic and NOTHING ELSE. No case, no profile, no roster,
// no journal, no date. There is no parameter through which the user's data
// could arrive, which means the panel this feeds cannot leak: not by
// discipline, not by review, but because the type signature does not admit it.
//
// That is deliberate and it is the whole architecture of the panel. Anything
// derived from the caseload -- the chase line, the maintenance line, the
// exposure roll-up, "delr has no statute for your residency" -- is a fact
// about a PERSON and stays on the page beside the buttons that act on it.
// Anything that explains the PROGRAM is the same for every user on every day
// and lives here. Draw that line once, in a function signature, and it cannot
// drift.
//
// It also makes this an ASSET in the sense RULES means: authored, shippable,
// reviewable, safe to paste into a bug report. A panel that could hold a
// broker name would be state.
//
// WHY IT IS CORE AND NOT A PILE OF `set_markup` CALLS
// ---------------------------------------------------
// Two reasons, and the second is the one that will matter later.
//
// The first is that the selftest can reach it. Prose built inline in
// `Shell_zones.cpp` is unreachable to every check in this program; prose
// behind a pure function is exhaustible -- see the checks, which walk every
// topic and refuse an empty one. A window that renders a blank panel because
// somebody added an enumerator and forgot the leaf is a bug that ships.
//
// The second is that s20's flow chart wants the SAME table. The chart names
// the stages and the panel explains them, and the one thing worse than no
// explanation is two that disagree. One table, two renderers.
//
// WHAT DOES NOT GO IN HERE
// ------------------------
// Not a manual. Every leaf answers "what is this and what do I do here" and
// stops. If a leaf needs a scrollbar it has become documentation, and
// documentation belongs in the docs repo where it can be read at length by
// somebody who chose to.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr::core {

// The panel's addressable units. Two kinds, and the distinction is what the
// user is looking at when the panel changes:
//
//   PLACES -- a page. Shown while nothing more specific is in focus.
//   ACTS   -- a button. Shown while the pointer or the keyboard is on it.
//
// The act leaves are why this exists at all rather than being four page
// blurbs: a tooltip is a 400ms hover gamble on text that took a paragraph to
// get right, and the paragraph is the part that was worth writing.
enum class Topic {
    // ── places ──────────────────────────────────────────────────────────────
    Roster,      // the 544 companies, and what a roster is FOR
    Cases,       // the listings you are working
    Trend,       // whether the pile is shrinking
    You,         // the person the search terms describe
    Tunnel,      // where the fetches go out from

    // ── acts ────────────────────────────────────────────────────────────────
    AddCase,     // paste a listing address
    Check,       // fetch the page and judge it
    Compose,     // draft the request
    Teach,       // tell delr how to read a page
    Paste,       // judge a page the user copied
    Reply,       // record what came back
    SaveProfile, // write the profile to disk
    Allowance,   // what delr may start without being asked

    // ── the whole shape ─────────────────────────────────────────────────────
    // The chart's own leaf. Reached from the panel's button rather than from a
    // page, because it is the answer to "how does this all fit together",
    // which is not a question about the page you happen to be on.
    Lifecycle
};

// One leaf. Four fields, and the split is not decorative -- it is the shape
// every one of these paragraphs turned out to have when they were written.
struct Guide {
    // What this is, in a phrase. Sentence case, no trailing period.
    std::string title;

    // Two or three short paragraphs, separated by a blank line. What the thing
    // is, and why it is arranged the way it is.
    std::string body;

    // The work, in order, when there IS an order. Empty for leaves that
    // describe a place rather than a procedure. Numbered by the renderer, not
    // here -- the surface decides nothing, including where the digits go.
    std::vector<std::string> steps;

    // The sentence the user's intuition gets wrong, or the absence that needs
    // explaining. Optional, and used sparingly: a panel where every leaf ends
    // in a warning is a panel nobody finishes reading.
    //
    // This field exists because of s18 and s19's twin findings -- the teaching
    // window has no fetch button and the reply window has no paste box, both
    // deliberately, and BOTH ABSENCES HAD TO SAY SO ON SCREEN, because an
    // absence explains nothing and a user who cannot find the box concludes
    // the feature is broken. That is a recurring shape and it earned a field.
    std::string caution;
};

// The one entry point. Total: every Topic has a leaf, and the checks enforce
// it by walking `guide_topics()`.
//
// Pure, and pure in the strong sense -- it reads no file, no clock and no
// global. Same answer on every machine on every day for every user, which is
// the property the panel is built on.
Guide guide_for(Topic t);

// Every topic, in panel order. Exists for the selftest, which cannot
// enumerate an enum on its own, and for any future surface that wants an
// index of the whole guide.
std::vector<Topic> guide_topics();

// Stable identifier, for logs and for the widget registry. NOT a display
// string -- the display string is `Guide::title`, which is translatable and
// changeable without moving a log line.
const char* topic_name(Topic t);

}  // namespace delr::core
