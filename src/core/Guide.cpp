#include "core/Guide.hpp"

// The table. Prose, and it is the deliverable -- see the header for why it is
// here rather than inline in the window that renders it.
//
// House style for a leaf, arrived at by writing all eleven:
//   - The body says what the thing IS before it says what to do with it. A
//     user who does not know what a roster is cannot follow a step list.
//   - Short paragraphs. Two, three at the outside. The panel is ~300px wide
//     and a wall of text in a narrow column is the defect this module exists
//     to fix, not a smaller version of it.
//   - `caution` is for the thing the user's intuition gets WRONG, not for a
//     disclaimer. If it could be deleted without anybody being surprised
//     later, delete it.
namespace delr::core {

namespace {

// Kept as a helper rather than repeated, because every act leaf that describes
// a refusal ends up wanting the same sentence shape and they should not drift.
const char* const k_not_sent =
    "Saving sends nothing. Your details leave this machine only in a request "
    "you approve, or a follow-up that repeats one.";

}  // namespace

Guide guide_for(Topic t) {
    switch (t) {

    // ── places ──────────────────────────────────────────────────────────────

    case Topic::Roster:
        return {
            "The roster",
            "These are companies registered with California as data brokers -- "
            "businesses whose trade is collecting and selling personal "
            "information about people they have no relationship with.\n\n"
            "Being on this list does not mean a company holds anything about "
            "you. It means that if one does, it is in the business of selling "
            "it. Finding out which ones actually list you is the first half of "
            "the job, and it is the half only you can do.",
            {
                "Pick a company and open its site in your browser.",
                "Search for yourself the way anyone else would.",
                "If you find a listing, copy that page's address and add it as "
                "a case.",
                "If you find nothing, move to the next company.",
            },
            "delr will not search these sites for you, and that is a "
            "refusal rather than a missing feature: a program that searched "
            "them all would hand every data broker on the list a fresh, "
            "complete set of search terms about you -- which is precisely what "
            "you are here to stop."
        };

    case Topic::Cases:
        return {
            "Cases",
            "One case for each listing you found. A case holds two different "
            "kinds of fact and keeps them apart on purpose: what delr saw with "
            "its own reading of the page, and what you have told it a company "
            "said.\n\n"
            "The lines above the buttons are worked out fresh every time this "
            "page draws -- from the cases, the history, the law for your "
            "state, and today's date. Nothing on them is a stored verdict, "
            "which is why they can be right tomorrow as well as today.",
            {},
            "A case reaches \"removed\" when delr has read the page itself and "
            "failed to find you there, twice. A page you pasted counts, and the "
            "case is marked as resting on it. A company writing to say the "
            "record is gone is recorded, dated, and believed by nobody -- what "
            "it earns is a look."
        };

    case Topic::Trend:
        return {
            "Trend",
            "Whether this is working: how many sites list you, how many are "
            "new, and how long one takes to come down after you ask.\n\n"
            "Every doubt counts as still listed. A page delr could not see, a "
            "single clean absence, a company's letter and a listing you gave "
            "up on all stay in the count until delr has read for itself that "
            "you are gone, off its own fetch or a page you pasted. "
            "So the number can be too high and should not be too low.",
            {},
            "\"Found\" is the day you added a listing, not the day it went up, "
            "so a week of searching makes the count rise. \"Came back\" is the "
            "one to watch: delr saw that listing gone and then saw it again."
        };

    case Topic::You:
        return {
            "You",
            "The terms that let delr tell whether a page it fetched is about "
            "you rather than about somebody with a similar name. Names you "
            "have gone by, addresses you have lived at, numbers, handles.\n\n"
            "Residency is the one field here that is not a search term. It "
            "decides which law your requests can cite, and therefore whether a "
            "request is a demand with a deadline or a polite ask.",
            {},
            "This file is written readable only by you and never leaves this "
            "machine. Every term you add widens what delr can recognise -- and "
            "widens what delr is holding. Add what the job needs."
        };

    case Topic::Tunnel:
        return {
            "The tunnel",
            "Checking a listing means asking a broker's own server for a page, "
            "and every such request arrives somewhere carrying an address.\n\n"
            "Without a tunnel that is your home connection, arriving at a "
            "company whose entire business is assembling profiles from exactly "
            "this kind of trace. The tunnel is not about hiding wrongdoing; it "
            "is about not paying for a removal in fresh data.",
            {
                "Detect the tunnel interface delr should send through.",
                "Confirm that name lookups go through it too.",
                "Save. delr will not fetch until this passes.",
            },
            "A brand-new policy refuses everything. That is the correct state "
            "for a program that has not yet been told where its traffic may "
            "go, and it is why the check button is dark on a first run."
        };

    // ── acts ────────────────────────────────────────────────────────────────

    case Topic::AddCase:
        return {
            "Add a case",
            "Paste the web address of a listing you found in your browser. "
            "That address is what delr will go back and look at, every time it "
            "checks -- so the case is really the address.",
            {},
            "Paste the page that shows the listing itself, not the search "
            "results that led you to it. A results page changes as the site's "
            "index does, and a check against one measures the index rather "
            "than your listing."
        };

    case Topic::Check:
        return {
            "Check",
            "Fetches the selected listing through the tunnel and reads what "
            "comes back using the rules delr has for that company.\n\n"
            "Three things can happen. The listing is still there. The listing "
            "is demonstrably gone. Or the page could not be read at all.",
            {},
            "The third is not the second. A block, a captcha, a redirect or a "
            "wall is delr failing to SEE, and it never rounds to \"removed\". "
            "A tool that guessed in your favour here would be telling you the "
            "job was done on the days it could not do the job."
        };

    case Topic::Compose:
        return {
            "Compose the request",
            "Drafts the opt-out request for the selected company, citing "
            "whatever the law of your state actually gives you.\n\n"
            "Copy it, send it from your own mail, and then tell delr the date "
            "you sent it. The date is what starts the clock.",
            {},
            "delr will not bluff on your behalf. Where no statute covers you "
            "the letter asks rather than demands, because a citation that does "
            "not exist can be checked in thirty seconds by the person reading "
            "it -- and you would find out it was fiction at the worst possible "
            "moment."
        };

    case Topic::Teach:
        return {
            "Teach the page",
            "The repair for a check that came back unreadable. Open the "
            "listing in your browser, copy the whole page, paste it here, and "
            "point out what on it means \"this listing is present\" -- and what "
            "a page looks like when the listing is gone.\n\n"
            "delr keeps the rule it learns. It does not keep the page.",
            {},
            "There is no fetch button in that window, on purpose. The "
            "companies most in need of teaching are exactly the ones refusing "
            "delr's fetch, so a button that fetched would fail precisely where "
            "it was needed."
        };

    case Topic::Paste:
        return {
            "Check a pasted page",
            "For the sites that turn delr away. Open the listing in your "
            "browser, copy the whole page, and paste it here. delr reads it "
            "with the same rule it would use on a page it fetched.\n\n"
            "Nothing is sent, and the page is not kept. Two pasted pages that "
            "say the listing is gone, copied on different days, are enough to "
            "close a case. It is then marked page-pasted, not self-verified.",
            {},
            "delr can read a page you paste, but it cannot see where the page "
            "came from. Copy it from the listing's own address, on the day you "
            "paste it."
        };

    case Topic::Reply:
        return {
            "Record a reply",
            "When a company writes back, this records the date it arrived and "
            "what the answer does to the clock -- acknowledged, extended, "
            "refused, still verifying, or claimed done.\n\n"
            "The date is the part that matters. It is what a complaint to a "
            "regulator runs on, and it is the thing your own sent-mail folder "
            "is worst at proving to somebody else.",
            {},
            "There is no box for the letter itself, and there is not going to "
            "be one. A reply names you, usually quotes the listing back, and "
            "often carries a case reference tied to your identity -- and the "
            "history file is the one most likely to leave this machine."
        };

    case Topic::SaveProfile:
        return {
            "Save",
            "Writes what you have typed to disk, readable only by your own "
            "account.",
            {},
            k_not_sent
        };

    case Topic::Allowance:
        return {
            "What delr may do on its own",
            "Out of the box delr starts nothing by itself. You can let it "
            "recheck your listings as they come due, for a day, a week, 30 "
            "days, or until you turn it off.\n\n"
            "When the time runs out it goes back to waiting for you. Change it "
            "from \"What delr may do\" in the menu.",
            {},
            "It works while delr is open, one listing every few minutes, and on a timer if you set one up (see the README). "
            "Listings delr could not read anyway are left for you, because a "
            "visit the company records and delr learns nothing from is a bad "
            "trade.\n\nWith a mailbox set up you can also let it send a follow-up "
            "when a company misses its deadline: once per deadline, and only "
            "where delr sent the first request. It cannot read replies, so "
            "record them. The first request to a company always waits for you."
        };

    // ── the whole shape ─────────────────────────────────────────────────────

    case Topic::Lifecycle:
        return {
            "How delr works",
            "Three things here are yours to do and the rest is delr's. The "
            "short list is the point: delr cannot put a letter in the post and "
            "cannot read your inbox, so at those two moments it has to be "
            "told.\n\n"
            "Everything else -- looking at the page, judging what it says, "
            "counting the days your state allows, noticing when a company has "
            "run out of them -- happens without you.",
            {
                "You add the case. delr opens it: found, nothing asked yet.",
                "delr reads the live page: listed, gone, or a wall.",
                "You send the request delr drafted. delr starts the clock your "
                "state sets.",
                "delr chases: waiting, overdue, or -- honestly -- untimed, "
                "where no law covers you.",
                "You record their reply. delr books another look, because a "
                "claim is not a removal.",
                "delr closes the case, after reading twice that the listing is "
                "gone.",
            },
            "Note where the work stops being yours. After the request goes "
            "out, the only thing asked of you is to forward what arrives -- "
            "the counting, the checking and the contradicting are the parts "
            "you were paying a removal service for."
        };
    }

    // Unreachable for any declared enumerator, and deliberately not a default:
    // adding a Topic should make this function fail to compile under -Wswitch
    // rather than silently return a blank leaf at run time.
    return {};
}

std::vector<Topic> guide_topics() {
    return {
        Topic::Roster, Topic::Cases, Topic::Trend, Topic::You, Topic::Tunnel,
        Topic::AddCase, Topic::Check, Topic::Compose, Topic::Teach,
        Topic::Paste, Topic::Reply, Topic::SaveProfile, Topic::Allowance,
        Topic::Lifecycle,
    };
}

const char* topic_name(Topic t) {
    switch (t) {
    case Topic::Roster:      return "roster";
    case Topic::Cases:       return "cases";
    case Topic::Trend:       return "trend";
    case Topic::You:         return "you";
    case Topic::Tunnel:      return "tunnel";
    case Topic::AddCase:     return "add-case";
    case Topic::Check:       return "check";
    case Topic::Compose:     return "compose";
    case Topic::Teach:       return "teach";
    case Topic::Paste:       return "paste";
    case Topic::Reply:       return "reply";
    case Topic::SaveProfile: return "save-profile";
    case Topic::Allowance:   return "allowance";
    case Topic::Lifecycle:   return "lifecycle";
    }
    return "unknown";
}

}  // namespace delr::core
