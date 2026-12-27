// core/Teach -- authoring a page rule by reading a page. See the header for
// the two-sample argument and for why `CarriesNeedle` blocks.
#include "core/Teach.hpp"

#include <algorithm>
#include <set>

namespace delr::core {
namespace {

// Long enough that a whole paragraph gets a warning, short enough that a real
// marker never does. Markers people actually write are three to eight words;
// this is roughly twenty.
constexpr std::size_t kMaxMarker = 120;

// A phrase carries one of the user's own terms when the term is IN it -- not
// the other way round. A marker "john smith" contains the needle "john smith";
// a marker "search results for" contains no needle even on a page that does.
// The comparison is against the marker alone, so a perfectly good marker is
// not refused for the company it keeps on the page.
bool carries_needle(const std::string& marker_text, const PageNeedles& n) {
    for (const std::string& t : n.terms) {
        const std::string needle = page_text(t);
        // A needle under kMinMarker would match half the phrases on earth --
        // a middle initial, a two-letter state. `needles_for` already refuses
        // to produce those, and this is the second line of the same defence.
        if (needle.size() < kMinMarker) continue;
        if (marker_text.find(needle) != std::string::npos) return true;
    }
    return false;
}

bool in_list(const std::vector<std::string>& list, const std::string& norm) {
    for (const std::string& m : list)
        if (page_text(m) == norm) return true;
    return false;
}

// Which page a bucket is judged against, and which one it must NOT appear on.
// The whole of the two-sample argument, in a table.
Sample judged_against(Bucket b) {
    return b == Bucket::Absent ? Sample::Gone : Sample::Listing;
}

}  // namespace

const char* bucket_name(Bucket b) {
    switch (b) {
        case Bucket::Fingerprint: return "fingerprint";
        case Bucket::Present:     return "present";
        case Bucket::Absent:      return "absent";
    }
    return "unknown";
}

const char* bucket_text(Bucket b) {
    switch (b) {
        case Bucket::Fingerprint:
            return "Is this the broker's page at all? Something from the site "
                   "itself that survives a redesign — a brand name, a footer "
                   "line. It should be on both pages. One or two is plenty; "
                   "every extra one is another thing that can rot.";
        case Bucket::Present:
            return "The broker saying the record is there. Any one of these "
                   "matching is enough, so it is worth adding the wording from "
                   "each page layout you have seen.";
        case Bucket::Absent:
            return "The broker saying nothing is there — their own “no results” "
                   "copy. These are what decide that a listing has been "
                   "removed, so they are the ones worth being sure about.";
    }
    return "";
}

const char* sample_name(Sample s) {
    return s == Sample::Listing ? "listing" : "gone";
}

// ─────────────────────────────────────────────────────────────────────────────
// The draft
// ─────────────────────────────────────────────────────────────────────────────
void teach_set_sample(TeachDraft& d, Sample which, const std::string& body) {
    PageSample& s = (which == Sample::Listing) ? d.listing : d.gone;
    s.body = body;
    s.text = page_text(body);
}

const PageSample& teach_sample(const TeachDraft& d, Sample which) {
    return (which == Sample::Listing) ? d.listing : d.gone;
}

void teach_clear(TeachDraft& d) { d = TeachDraft{}; }

const std::vector<std::string>& teach_list(const TeachDraft& d, Bucket b) {
    switch (b) {
        case Bucket::Present: return d.present;
        case Bucket::Absent:  return d.absent;
        case Bucket::Fingerprint:
        default:              return d.fingerprint;
    }
}

namespace {
std::vector<std::string>& mutable_list(TeachDraft& d, Bucket b) {
    switch (b) {
        case Bucket::Present: return d.present;
        case Bucket::Absent:  return d.absent;
        case Bucket::Fingerprint:
        default:              return d.fingerprint;
    }
}
}  // namespace

// ─────────────────────────────────────────────────────────────────────────────
// What is wrong with this phrase
// ─────────────────────────────────────────────────────────────────────────────
const char* marker_problem_name(MarkerProblem p) {
    switch (p) {
        case MarkerProblem::None:          return "none";
        case MarkerProblem::Blank:         return "blank";
        case MarkerProblem::TooShort:      return "too-short";
        case MarkerProblem::CarriesNeedle: return "carries-needle";
        case MarkerProblem::NotOnThisPage: return "not-on-this-page";
        case MarkerProblem::AlreadyListed: return "already-listed";
        case MarkerProblem::InOtherBucket: return "in-other-bucket";
        case MarkerProblem::OnBothPages:   return "on-both-pages";
        case MarkerProblem::TooLong:       return "too-long";
        case MarkerProblem::OnlyOnOnePage: return "only-on-one-page";
        case MarkerProblem::Untestable:    return "untestable";
    }
    return "unknown";
}

const char* marker_problem_text(MarkerProblem p) {
    switch (p) {
        case MarkerProblem::None:
            return "Added.";
        case MarkerProblem::Blank:
            return "There is nothing there to match on.";
        case MarkerProblem::TooShort:
            return "Too short to mean anything — a marker that brief will match "
                   "pages it has nothing to do with. Take in a few more words.";
        case MarkerProblem::CarriesNeedle:
            return "That phrase has your own details in it, so it cannot go in "
                   "a rule. Rules describe a broker's page and get shared; this "
                   "one would carry you along with it. Pick wording the page "
                   "would show for anybody.";
        case MarkerProblem::NotOnThisPage:
            return "That phrase is not on the page this list is judged against, "
                   "so nothing here has ever seen it match.";
        case MarkerProblem::AlreadyListed:
            return "Already in this list.";
        case MarkerProblem::InOtherBucket:
            return "That phrase is already in one of the other two lists. A "
                   "string that means two things at once makes every check "
                   "come back ambiguous.";
        case MarkerProblem::OnBothPages:
            return "That phrase is on both pages, so it says nothing about "
                   "whether the record is there — it is part of the site. It "
                   "belongs in the fingerprint.";
        case MarkerProblem::TooLong:
            return "Added, but that is a long one. A whole sentence breaks the "
                   "next time somebody edits a word of it; a short phrase from "
                   "the middle of it lasts longer.";
        case MarkerProblem::OnlyOnOnePage:
            return "Added. It is only on one of the two pages, though, and a "
                   "fingerprint is meant to be on both — otherwise every check "
                   "against the other page shape will refuse.";
        case MarkerProblem::Untestable:
            return "Added, but the page this list is judged against has not "
                   "been captured, so nothing could be checked about it yet.";
    }
    return "";
}

bool marker_problem_blocking(MarkerProblem p) {
    switch (p) {
        case MarkerProblem::None:
        case MarkerProblem::TooLong:
        case MarkerProblem::OnlyOnOnePage:
        case MarkerProblem::Untestable:
            return false;
        default:
            return true;
    }
}

MarkerProblem teach_marker_problem(const TeachDraft& d, Bucket b,
                                   const std::string& marker) {
    const std::string norm = page_text(marker);

    // The cheap refusals first, in the order that makes the message useful:
    // "there is nothing there" before "it is too short" before anything about
    // where it appears.
    if (norm.empty())              return MarkerProblem::Blank;
    if (norm.size() < kMinMarker)  return MarkerProblem::TooShort;

    // Before anything about the page. A phrase carrying the user's own details
    // is refused whether or not it would have made a good marker, and saying
    // so first means the reason they get is the real one.
    if (carries_needle(norm, d.needles)) return MarkerProblem::CarriesNeedle;

    if (in_list(teach_list(d, b), norm)) return MarkerProblem::AlreadyListed;
    for (Bucket other : {Bucket::Fingerprint, Bucket::Present, Bucket::Absent})
        if (other != b && in_list(teach_list(d, other), norm))
            return MarkerProblem::InOtherBucket;

    // ── The two-sample judgments ─────────────────────────────────────────────
    if (b == Bucket::Fingerprint) {
        // Judged against EVERY page captured, not against a nominated one.
        // Chrome has no home page: it is the part that is the same wherever
        // you look, so the test is "on all of them", and with one sample in
        // hand that weakens to "on that one" rather than becoming unanswerable.
        const bool have_any = d.listing.have() || d.gone.have();
        if (!have_any) return MarkerProblem::Untestable;

        const bool on_listing = d.listing.have() && page_contains(d.listing.text, norm);
        const bool on_gone    = d.gone.have()    && page_contains(d.gone.text, norm);
        if (!on_listing && !on_gone) return MarkerProblem::NotOnThisPage;
        // Missing from one of two captured pages is not chrome. ALL-semantics
        // means a fingerprint built from it refuses every check against the
        // other page shape -- which, for the gone page, means never noticing a
        // removal.
        if (d.listing.have() && d.gone.have() && !(on_listing && on_gone))
            return MarkerProblem::OnlyOnOnePage;
    } else {
        const PageSample& mine  = teach_sample(d, judged_against(b));
        const PageSample& other = teach_sample(d, b == Bucket::Absent
                                                      ? Sample::Listing : Sample::Gone);
        if (!mine.have()) return MarkerProblem::Untestable;
        if (!page_contains(mine.text, norm)) return MarkerProblem::NotOnThisPage;
        if (other.have() && page_contains(other.text, norm))
            return MarkerProblem::OnBothPages;
    }

    if (norm.size() > kMaxMarker) return MarkerProblem::TooLong;
    return MarkerProblem::None;
}

MarkerProblem teach_add(TeachDraft& d, Bucket b, const std::string& marker) {
    const MarkerProblem p = teach_marker_problem(d, b, marker);
    if (marker_problem_blocking(p)) return p;
    // Stored NORMALISED. The rule file then holds exactly the string the
    // matcher will use, so what a maintainer reads in the file is what runs --
    // and a marker copied out of it and pasted back in behaves the same way.
    mutable_list(d, b).push_back(page_text(marker));
    return p;
}

void teach_remove(TeachDraft& d, Bucket b, const std::string& marker) {
    const std::string norm = page_text(marker);
    std::vector<std::string>& list = mutable_list(d, b);
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const std::string& m) { return page_text(m) == norm; }),
               list.end());
}

// ─────────────────────────────────────────────────────────────────────────────
// Suggestions
// ─────────────────────────────────────────────────────────────────────────────
std::vector<Suggestion> teach_suggestions(const TeachDraft& d, std::size_t max) {
    std::vector<Suggestion> out;
    if (!d.listing.have() && !d.gone.have()) return out;

    // Order matters and it is the order the lists are collected in: absence
    // first. Those are the phrases a person cannot see from their own listing
    // and the ones that decide a removal, so they lead even when there are
    // sixty fingerprint candidates competing for the space.
    std::set<std::string> seen;
    auto collect = [&](const PageSample& from, const PageSample& against,
                       Bucket only_here, bool want_both) {
        if (!from.have()) return;
        for (const std::string& seg : page_segments(from.body)) {
            if (seg.size() < kMinMarker) continue;
            // Dropped, not offered and refused. See the header: putting the
            // user's own address on screen in a suggestion list is the harm,
            // and declining it afterwards does not undo it.
            if (carries_needle(seg, d.needles)) continue;
            if (in_list(d.fingerprint, seg) || in_list(d.present, seg) ||
                in_list(d.absent, seg))
                continue;

            const bool on_other = against.have() && page_contains(against.text, seg);
            // With only one page captured, `on_other` is false for everything
            // and the classification collapses to "candidate marker for this
            // page". That is honest -- the module cannot tell chrome from
            // content with one sample, and it does not pretend to.
            if (against.have() && on_other != want_both) continue;
            if (!against.have() && want_both) continue;

            if (!seen.insert(seg).second) continue;
            out.push_back({seg, only_here});
            if (out.size() >= max) return;
        }
    };

    collect(d.gone, d.listing, Bucket::Absent, false);
    if (out.size() < max) collect(d.listing, d.gone, Bucket::Present, false);
    if (out.size() < max) collect(d.listing, d.gone, Bucket::Fingerprint, true);
    return out;
}

// ─────────────────────────────────────────────────────────────────────────────
// Running the rule while it is being written
// ─────────────────────────────────────────────────────────────────────────────
const char* readiness_name(Readiness r) {
    switch (r) {
        case Readiness::NoBroker:      return "no-broker";
        case Readiness::NoSample:      return "no-sample";
        case Readiness::NoFingerprint: return "no-fingerprint";
        case Readiness::NoPresent:     return "no-present";
        case Readiness::NoAbsent:      return "no-absent";
        case Readiness::ListingWrong:  return "listing-wrong";
        case Readiness::GoneWrong:     return "gone-wrong";
        case Readiness::Invalid:       return "invalid";
        case Readiness::UntestedGone:  return "untested-gone";
        case Readiness::Ready:         return "ready";
    }
    return "unknown";
}

const char* readiness_text(Readiness r) {
    switch (r) {
        case Readiness::NoBroker:
            return "Pick which broker this rule is for.";
        case Readiness::NoSample:
            return "Capture a page first — paste one in, or fetch it.";
        case Readiness::NoFingerprint:
            return "No fingerprint yet. Without one, a login wall or an error "
                   "page would be read as a listing, or worse, as a removal.";
        case Readiness::NoPresent:
            return "Nothing yet that says the record is there.";
        case Readiness::NoAbsent:
            return "Nothing yet that says the record is gone. This is the half "
                   "that decides a listing has been removed, and it can only "
                   "be read off a page where the broker says so.";
        case Readiness::ListingWrong:
            return "The page where the record IS there does not read as a "
                   "listing yet. Until it does, this rule would refuse every "
                   "live check.";
        case Readiness::GoneWrong:
            return "The page where the record is GONE does not read as a "
                   "removal yet. Until it does, this rule would never notice a "
                   "listing coming down.";
        case Readiness::Invalid:
            return "The rule this would produce does not pass the checks the "
                   "file itself has to pass — see below.";
        case Readiness::UntestedGone:
            return "Good on the page you captured. The other one was never "
                   "captured, though, so the half that decides “removed” has "
                   "not been run against anything. Savable, and worth coming "
                   "back to.";
        case Readiness::Ready:
            return "Both pages read correctly: the listing comes back present, "
                   "the empty one comes back absent. This rule works.";
    }
    return "";
}

bool readiness_savable(Readiness r) {
    return r == Readiness::Ready || r == Readiness::UntestedGone;
}

TeachPreview teach_preview(const TeachDraft& d) {
    TeachPreview out;

    if (d.broker_id.empty()) { out.readiness = Readiness::NoBroker; return out; }
    if (!d.listing.have() && !d.gone.have()) {
        out.readiness = Readiness::NoSample;
        return out;
    }

    const PageRule rule = teach_rule(d, "");
    out.problems = rules_validate({rule});

    // The lists BEFORE the run, because "you have no absent markers" is a more
    // useful sentence than "the gone page came back Silent" -- they are the
    // same fact and only one of them says what to do about it.
    if (rule.fingerprint.empty()) { out.readiness = Readiness::NoFingerprint; return out; }
    if (rule.present.empty())     { out.readiness = Readiness::NoPresent;     return out; }
    if (rule.absent.empty())      { out.readiness = Readiness::NoAbsent;      return out; }

    // ── The run ──────────────────────────────────────────────────────────────
    // A synthetic 200, because these bytes came off a page that was served.
    // The samples are handed over as BODIES, not as normalised text: whatever
    // `page_check` does to a body on a live check it does here, so the preview
    // is the same code path and not a rehearsal of it.
    if (d.listing.have()) {
        out.ran_listing = true;
        out.listing = page_check(&rule, 200, d.listing.body, d.needles);
    }
    if (d.gone.have()) {
        out.ran_gone = true;
        out.gone = page_check(&rule, 200, d.gone.body, d.needles);
    }

    if (out.ran_listing && out.listing != PageVerdict::Present) {
        out.readiness = Readiness::ListingWrong;
        return out;
    }
    // Either absence verdict is a pass here. `NeedleAbsent` is the rule
    // correctly fingerprinting the page and not finding the person on it,
    // which on a `needs_needle` broker is exactly what a removal looks like.
    if (out.ran_gone && out.gone != PageVerdict::Absent &&
        out.gone != PageVerdict::NeedleAbsent) {
        out.readiness = Readiness::GoneWrong;
        return out;
    }

    // Last, and after the run: a rule can be structurally sound and still read
    // both pages correctly, and a validator complaint that does not stop it
    // from working should not outrank a sentence about what it just did.
    if (!out.problems.empty()) { out.readiness = Readiness::Invalid; return out; }

    out.readiness = (out.ran_listing && out.ran_gone) ? Readiness::Ready
                                                     : Readiness::UntestedGone;
    return out;
}

// ─────────────────────────────────────────────────────────────────────────────
// The rule that comes out
// ─────────────────────────────────────────────────────────────────────────────
PageRule teach_rule(const TeachDraft& d, const std::string& today) {
    PageRule p;
    p.broker_id    = d.broker_id;
    p.fingerprint  = d.fingerprint;
    p.present      = d.present;
    p.absent       = d.absent;
    p.needs_needle = d.needs_needle;
    p.funnel_only  = false;   // a funnel-only broker has no page to teach FROM
    p.reviewed     = today;   // earned, not typed -- see the header
    p.notes        = d.notes;
    return p;
}

TeachDraft teach_from_rule(const PageRule& p) {
    TeachDraft d;
    d.broker_id    = p.broker_id;
    d.fingerprint  = p.fingerprint;
    d.present      = p.present;
    d.absent       = p.absent;
    d.needs_needle = p.needs_needle;
    d.notes        = p.notes;
    return d;
}

std::string teach_log_ref(const TeachDraft& d) {
    return "teach: broker:" + (d.broker_id.empty() ? std::string("<none>") : d.broker_id) +
           " " + std::to_string(d.fingerprint.size()) + " fingerprint, " +
           std::to_string(d.present.size()) + " present, " +
           std::to_string(d.absent.size()) + " absent; samples " +
           (d.listing.have() ? "listing" : "-") + "/" +
           (d.gone.have() ? "gone" : "-");
}

}  // namespace delr::core
