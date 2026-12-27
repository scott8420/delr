#pragma once
#include "core/PageRules.hpp"

#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Teach -- authoring a page rule by reading a page, not by writing JSON.
//
// s15 named this a design gap rather than a content problem and it has led the
// open items ever since: the only way to produce a `PageRule` was curl, grep,
// and a hand-edited file. That is not a workflow a user has; it is a workflow
// WE have, and shipping it as the answer would mean every broker in the roster
// stays unreadable until one of us sits down with a terminal.
//
// This module is the pure half. It holds a draft, judges every phrase somebody
// wants to put in it, and -- the part that matters -- RUNS the rule as it is
// being built, so the author sees the verdict change instead of guessing.
//
// GTK-free and clockless like the rest of core. `today` arrives as an argument
// in the one place a date is needed.
//
// ── THE TWO SAMPLES ──────────────────────────────────────────────────────────
//
// A rule cannot be authored from one page, and this is the thing the old
// curl-and-grep workflow quietly got wrong.
//
// `present` markers are the broker saying the record is there. `absent`
// markers are the broker saying nothing is there. Those two sentences never
// appear on the same page, so a person looking at their own live listing can
// see half a rule and has to INVENT the other half from memory of what a "no
// results" page looks like. An invented absent marker is the worst artefact
// this program can hold: it is the string that decides a listing was removed.
//
// So the draft holds two pages -- one where the record was there, one where
// the broker said it was gone (search a name nobody has, or come back after a
// removal) -- and every judgment below is made against BOTH:
//
//   fingerprint  should appear on both. That is what site chrome IS.
//   present      must appear on the listing page and NOT on the gone page.
//   absent       must appear on the gone page and NOT on the listing page.
//
// A marker that appears on both pages is not evidence about the listing, it is
// evidence about the site, and the middle column is where it belongs. Nobody
// can see that with one page open, which is why this is the module's centre
// and not a refinement of it.
//
// One sample is still allowed and produces a weaker answer that says so --
// `UntestedGone`. Refusing to work with one page would mean refusing every
// broker whose "no results" page the user has not thought to capture yet, and
// a half-rule that admits it is half is worth more than no rule at all.
//
// ── PII: THE REFUSAL THAT MAKES THIS FILE SHAREABLE ──────────────────────────
//
// The pages a person teaches from are their own listing pages. Their name is
// on them. Their city is on them. Their relatives are on them. And the natural
// thing to click when asked "what does this page say when the record is there"
// is the line that reads `John Smith, 52, Centerville TN` -- which is a
// perfect presence marker and an act of self-doxxing, because a rules file is
// the one artefact in this program that is MEANT to be shared. Rules go in
// git. Rules get contributed upstream. Rules are about markup and not about
// people, and that is exactly why nobody inspects them before passing them on.
//
// So `CarriesNeedle` is BLOCKING, not a warning. A phrase containing one of
// the user's own terms cannot be added to a rule at all, and the window says
// why. This single refusal is what lets the authored file be treated as
// shareable rather than as state -- see `paths::rules_local_file`.
//
// The draft itself is the other half of the discipline: it holds two broker
// pages about the user and a copy of the user's own needles, which makes it
// the most PII-dense struct in the program while it is alive. It is NEVER
// persisted -- not to the caseload, not to the journal, not to the log, and
// not into the rule it produces. Same shape as the fetched page dying in the
// worker's stack frame, and as the composed request that exists only to be
// handed to a mail client.
//
// Nothing in this file logs.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr::core {

// Which of the three lists a phrase is being offered to. Not a free-form
// string: three lists that answer three different questions, and every
// judgment below turns on which one.
enum class Bucket { Fingerprint, Present, Absent };
const char* bucket_name(Bucket b);
// What this list is FOR, in the words the window prints above it.
const char* bucket_text(Bucket b);

// Which page. `Listing` is a page where the record was there; `Gone` is one
// where the broker said nothing was.
enum class Sample { Listing, Gone };
const char* sample_name(Sample s);

// One captured page. `body` is as it arrived -- HTML from a fetch, or whatever
// a browser put on the clipboard -- and `text` is `page_text(body)`, computed
// once when the sample is set so the window can display it and the matcher can
// use it without either recomputing.
//
// PII. See the header.
struct PageSample {
    std::string body;
    std::string text;
    bool have() const { return !text.empty(); }
};

// ── The draft ────────────────────────────────────────────────────────────────
// A rule under construction, plus the evidence it is being built from. The
// evidence is the part that does not survive: `teach_rule` reads only the top
// half of this struct.
struct TeachDraft {
    std::string broker_id;
    std::vector<std::string> fingerprint;
    std::vector<std::string> present;
    std::vector<std::string> absent;
    bool needs_needle = false;
    std::string notes;

    // The evidence. Cleared with the window; never written anywhere.
    PageSample listing;
    PageSample gone;

    // The user's own terms, held here so `teach_marker_problem` can refuse a
    // phrase that carries one. Never copied into a rule.
    PageNeedles needles;
};

// Capture a page. Normalises once and stores both forms.
void teach_set_sample(TeachDraft& d, Sample which, const std::string& body);
const PageSample& teach_sample(const TeachDraft& d, Sample which);
// Forget one page. The window calls this when a sample is replaced, and on
// hide it clears the whole draft.
void teach_clear(TeachDraft& d);

// ── What is wrong with this phrase ───────────────────────────────────────────
// One judgment per candidate marker, in the vocabulary the window prints. The
// module says no far more often than a text field would, and that is the
// point: every one of these is a mistake the curl-and-grep workflow let
// through silently and only paid for months later, in a verdict.
enum class MarkerProblem {
    None,

    // ── Blocking ─────────────────────────────────────────────────────────────
    Blank,            // nothing left once normalised
    TooShort,         // under kMinMarker -- "no" matches every page ever written
    // The refusal this module exists for. See the header.
    CarriesNeedle,
    NotOnThisPage,    // the sample this bucket is judged against does not
                      // contain it. A marker nobody has seen match is a guess.
    AlreadyListed,    // already in this bucket
    InOtherBucket,    // in one of the other two. `rules_validate` refuses a
                      // string that is both present and absent; this catches it
                      // at the keystroke instead of at the file.
    // A present marker that is also on the gone page, or an absent marker also
    // on the listing page. Not evidence about the listing at all -- it is site
    // chrome, and the fingerprint is where it belongs. The window says so.
    OnBothPages,

    // ── Warnings: allowed, and worth saying out loud ─────────────────────────
    TooLong,          // a whole paragraph. Rots on the next word somebody edits.
    OnlyOnOnePage,    // a fingerprint seen on one of the two pages. Might be
                      // right; might be the thing that makes the rule refuse
                      // every check on the other page shape.
    Untestable,       // the sample this bucket is judged against was never
                      // captured, so none of the above could be checked
};
const char* marker_problem_name(MarkerProblem p);
// One sentence, addressed to the person who just clicked. Contains no page
// content and no needle -- safe to display, and there is nothing here worth
// logging anyway.
const char* marker_problem_text(MarkerProblem p);
// True for the ones that refuse. A warning still adds the marker.
bool marker_problem_blocking(MarkerProblem p);

// Judge `marker` for `bucket`, against the draft as it stands. The marker is
// normalised here, so a caller may hand over a raw selection straight off a
// text view.
MarkerProblem teach_marker_problem(const TeachDraft& d, Bucket b,
                                   const std::string& marker);

// Add it, unless the problem is blocking. Returns what it judged either way,
// so a caller has one call rather than two and cannot check one thing and add
// another.
MarkerProblem teach_add(TeachDraft& d, Bucket b, const std::string& marker);
void teach_remove(TeachDraft& d, Bucket b, const std::string& marker);
const std::vector<std::string>& teach_list(const TeachDraft& d, Bucket b);

// ── Suggestions ──────────────────────────────────────────────────────────────
// The two-sample design pays for itself twice. Having both pages does not only
// let the module CHECK a marker, it lets it propose one: a phrase on both
// pages is a fingerprint, a phrase only on the listing page is a presence
// marker, and a phrase only on the gone page is an absence marker. That is the
// whole classification, and it falls out of set arithmetic over
// `page_segments`.
//
// Nothing here is authoritative -- a suggestion is a starting point a person
// accepts or ignores, and the window presents them as such. Phrases carrying a
// needle are dropped entirely rather than offered and refused: proposing a
// user's own address as a marker and then declining to accept it would be a
// worse experience than never mentioning it, and it would put the string on
// screen in a list somebody screenshots.
struct Suggestion {
    std::string text;
    Bucket      suggests = Bucket::Fingerprint;
};
// Sorted most useful first: absence markers lead, because they are the half a
// person cannot see from their own listing and the half that decides whether a
// listing counts as removed. Then presence, then fingerprint.
std::vector<Suggestion> teach_suggestions(const TeachDraft& d,
                                          std::size_t max = 60);

// ── Running the rule while it is being written ───────────────────────────────
// The reason this is a teaching window and not a JSON editor with buttons.
// `page_check` is pure and the samples are right there, so the draft can be
// EXERCISED at every keystroke: the listing page must come back `Present` and
// the gone page must come back `Absent`, and if they do not, the rule is not
// finished no matter how many markers are in it.
//
// This is convergent evidence in miniature, and it is the first time in this
// program that the acceptance test for an artefact is visible to the person
// making it while they make it.
enum class Readiness {
    NoBroker,       // nothing to file it under
    NoSample,       // no page captured; nothing can be judged
    NoFingerprint,  // the anti-rot list is empty, so the rule would accept any page
    NoPresent,
    NoAbsent,
    ListingWrong,   // the listing page does not read as Present
    GoneWrong,      // the gone page does not read as Absent
    Invalid,        // `rules_validate` objects to the rule this would produce
    UntestedGone,   // everything checks out, but only one page was ever seen,
                    // so the half that decides "removed" is unproven
    Ready,
};
const char* readiness_name(Readiness r);
// The sentence under the preview. Says what is missing, or what is wrong.
const char* readiness_text(Readiness r);
// Whether the rule may be saved. `UntestedGone` CAN be saved -- see the header
// on why one sample is allowed -- and everything above it cannot.
bool readiness_savable(Readiness r);

struct TeachPreview {
    bool        ran_listing = false;
    bool        ran_gone    = false;
    PageVerdict listing     = PageVerdict::NoResponse;
    PageVerdict gone        = PageVerdict::NoResponse;
    Readiness   readiness   = Readiness::NoBroker;
    // Whatever `rules_validate` said about the rule this draft would produce.
    // Surfaced rather than swallowed: the validator is the same gate the file
    // has to pass on load, and finding out at load time that a taught rule is
    // malformed would be finding out too late.
    std::vector<std::string> problems;
};
TeachPreview teach_preview(const TeachDraft& d);

// ── The rule that comes out ──────────────────────────────────────────────────
// `reviewed` is set to `today`, and it is the one date in this program that is
// EARNED rather than typed: the person authoring this rule has just read the
// live page, which is exactly the act `PageRule::reviewed` claims happened.
// Every other way of setting that field is somebody asserting it.
//
// Reads only the rule half of the draft. The samples and the needles do not
// appear in the result -- that is enforced by what this function touches, and
// checked.
PageRule teach_rule(const TeachDraft& d, const std::string& today);

// Load a draft from a rule that already exists, so re-teaching a rotted rule
// starts from what is there instead of from nothing. Samples and needles are
// the caller's to fill; this touches neither.
TeachDraft teach_from_rule(const PageRule& p);

// COUNTS and a broker id, never a marker and never a page. The same job
// `Case::log_ref` and `profile_log_ref` do, for the same reason: a maintainer
// printing a draft while chasing a bug must not put a broker's page -- or the
// user's own name off it -- into a file that gets attached to an issue.
std::string teach_log_ref(const TeachDraft& d);

}  // namespace delr::core
