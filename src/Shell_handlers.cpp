// Handlers -- slot bodies. What a user action actually does.
#include "Shell.hpp"
#include "AboutWindow.hpp"
#include "Registry.hpp"
#include "Log.hpp"
#include "netcheck.hpp"

#include <glibmm/miscutils.h>
#include <glibmm/datetime.h>
#include <gtkmm/label.h>
#include <pangomm/layout.h>
#include "Paths.hpp"
#include "core/Corrections.hpp"
#include "core/Trend.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <vector>

namespace delr {

namespace {

// Set a derived line's text AND its visibility, together, always.
//
// s20, from Scott's first screenshot with the panel up: the cases page had a
// band of dead space above the buttons. The cause was four call sites doing
// `set_text("")` on a line with nothing to say -- and an EMPTY LABEL IS NOT AN
// ABSENT ONE. It still claims a line box and still claims its margins, so a
// page with two quiet lines silently grew ~50px of nothing between the facts
// and the acts.
//
// That was survivable while the page was the whole window. It stopped being
// survivable the moment the panel took a third of the width, which is the
// general shape of this session: the split did not CREATE these defects, it
// removed the slack that was hiding them.
//
// A helper rather than a rule, for the reason `Named<W>` and `Reported` exist:
// four sites that must each remember to hide is four chances to forget, and
// the one that gets forgotten is the one nobody looks at. Here there is
// nothing to remember -- an empty string is an invisible label by
// construction.
void say(widgets::Label& l, const std::string& text) {
    l.set_text(text);
    l.set_visible(!text.empty());
}

// A row in a list, wrapping rather than clipped.
//
// Same screenshot: the Spokeo row read `...indeterminate (no-tunnel) on
// 2026-08-24 [1 failed` and then stopped at the panel's edge. A bare
// `Gtk::Label` requests its natural width and lets the viewport cut whatever
// does not fit.
//
// WRAP AND NOT ELLIPSIZE, and that is the one real judgement in this repair.
// Ellipsizing is tidier and it would have hidden exactly the wrong thing: the
// tail of that row is the REASON a check came back unreadable and the count of
// failures behind it. This program's whole argument is that `Indeterminate`
// never rounds to `NotFound` and that provenance is a field rather than a
// footnote -- a list that silently drops the end of a verdict to look neat is
// that same rounding, done with pixels instead of logic.
//
// A two-line row is not a defect. A quietly truncated verdict is.
Gtk::Label* row_label(const std::string& text) {
    auto* row = Gtk::make_managed<Gtk::Label>(text);
    row->set_xalign(0.0f);
    row->set_margin(6);
    row->set_wrap(true);
    // Break between words, not mid-word: a broker name split across two lines
    // is unsearchable and reads as corruption.
    row->set_wrap_mode(Pango::WrapMode::WORD_CHAR);
    // Without this the label's natural width still drives the viewport and the
    // wrap never engages -- the row simply becomes as wide as its longest line
    // wants to be, and the clipping comes back.
    row->set_max_width_chars(1);
    row->set_hexpand(true);
    return row;
}

// One cell of the trend page's month table.
Gtk::Label* cell(const std::string& text, bool heading, bool number) {
    auto* l = Gtk::make_managed<Gtk::Label>(text);
    l->set_xalign(number ? 1.0f : 0.0f);
    l->add_css_class(heading ? "dim-label" : "numeric");
    return l;
}

}  // namespace

// Path resolution moved to `paths` in s12; these three stay as members so
// every call site in the Shell reads the same as it did, and so the core still
// never learns where a file came from. What changed is underneath: the roster
// and the rules are ASSETS and still sit beside the program, while the
// caseload and the policy are STATE and no longer do.
std::string Shell::roster_file() const { return paths::roster_file(); }

// Quit by closing the window rather than by asking the application to quit:
// the destructor is what hides the two member dialogs and joins the worker, and
// close() is what runs it. `Gtk::Application` exits when its last window goes.
void Shell::on_quit() { close(); }

void Shell::on_reload_roster() {
    const std::string file = roster_file();
    std::string err;
    m_roster = core::roster_load(file, &err);

    auto lg = log::get(log::Area::Roster);
    if (lg) {
        if (!err.empty()) lg->error("roster parse failed: {}", err);
        else              lg->info("roster loaded: {} broker(s)", m_roster.size());
    }

    // Laid over the roster every time it loads, and never saved back into it --
    // an import would undo the fix. See core/Corrections.
    std::string fix_err;
    const core::Corrections fixes =
        core::corrections_load(paths::corrections_file(), &fix_err);
    core::CorrectionReport crep;
    m_roster = core::corrections_apply(m_roster, fixes, &crep);
    if (lg) {
        if (!fix_err.empty()) lg->error("corrections parse failed: {}", fix_err);
        else               lg->info("corrections: {} of {} applied",
                                    crep.applied.size(), fixes.size());
        for (const auto& p : core::corrections_validate(fixes)) lg->warn("{}", p);
        for (const auto& id : crep.superseded)
            lg->warn("correction for {} not applied: the registry now lists a "
                     "different address", id);
        for (const auto& id : crep.unknown)
            lg->warn("correction for {}: no such broker in the roster", id);
    }

    // Validation is loud by design -- a bad roster is a bug in the DATA, and
    // the data is the asset (CANON: dead mapping entries lie about structure).
    const auto problems = core::roster_validate(m_roster);
    for (const auto& p : problems) if (lg) lg->warn("roster: {}", p);

    // Repaint the list.
    while (auto* row = m_roster_list.get_row_at_index(0)) m_roster_list.remove(*row);
    for (const auto& b : m_roster) {
        auto* row = row_label(
            b.name + "   [" + (b.closed ? "closed" : core::method_name(b.method)) + "]" +
            (b.requires_id ? "  (photo ID)" : "") +
            (b.ca_registered ? "  (CA registered)" : ""));
        // What a person needs to know before they start: that a site wants a
        // birth date, or removes only sealed records.
        if (!b.notes.empty()) row->set_tooltip_text(b.notes);
        m_roster_list.append(*row);
    }

    // The caption under the explainer, and it now says what the table IS and
    // what its tags MEAN. The tags were the last unexplained thing on the
    // page: `[web]` and `[drop]` are the difference between "fill in a form"
    // and "one state platform does it for every broker registered there", and
    // a user who cannot tell them apart cannot do step 2.
    //
    // The absolute path moved to the tooltip. It is the right answer to "which
    // file is this" and the wrong opening line for a page explaining what the
    // program is -- this is an ASSET, the same on every machine, so its
    // location is a maintenance detail rather than something to lead with.
    if (!err.empty()) {
        m_roster_status.set_text("Roster failed to parse: " + err);
    } else {
        m_roster_status.set_text(
            std::to_string(m_roster.size()) +
            " broker(s) delr knows how to reach.   [web] a form you fill in "
            "   [email] a message you send   [drop] California's platform, "
            "which relays to every broker registered there." +
            (problems.empty() ? "" : "   --   " + std::to_string(problems.size()) +
                                     " validation problem(s), see log"));
    }
    m_roster_status.set_tooltip_text(file);
}

// The caseload's path. Unlike the roster this file is PII -- it is a list of
// pages that expose this user, by URL -- so it lives under XDG rather than in
// the tree, and when encryption-at-rest lands it lands behind
// core::caseload_load and this line does not change.
std::string Shell::cases_file() const { return paths::cases_file(); }

// Table three's path. An asset like the roster, and its own file because it
// rots on a designer's schedule rather than a company's.
std::string Shell::rules_file() const { return paths::rules_file(); }
// The authored half. Neither asset nor state -- see `paths::rules_local_file`.
std::string Shell::rules_local_file() const { return paths::rules_local_file(); }

// ── Two files, one table (s18) ───────────────────────────────────────────────
// The shipped rules and the ones the user taught, merged, with the taught ones
// winning per broker. That ordering is the whole point: a shipped rule that
// rotted is exactly the thing somebody sits down to re-teach, and an update
// that later ships a fix must not silently discard the answer they worked out
// themselves. Deleting their copy is how they go back.
void Shell::on_reload_rules() {
    std::string err, local_err;
    const core::PageRules shipped = core::rules_load(rules_file(), &err);
    m_rules_local = core::rules_load(rules_local_file(), &local_err);
    m_rules = core::rules_merge(shipped, m_rules_local);

    auto lg = log::get(log::Area::Cases);
    if (lg) {
        if (!err.empty())       lg->error("page rules parse failed: {}", err);
        if (!local_err.empty()) lg->error("authored rules parse failed: {}", local_err);
        if (err.empty() && local_err.empty())
            lg->info("page rules loaded: {} shipped + {} authored = {}",
                     shipped.size(), m_rules_local.size(), m_rules.size());
    }

    // Validated AGAINST THE ROSTER, which is the whole reason this reload runs
    // after that one: a rule naming a broker nobody has is a rule that will
    // never fire, and it is the same class of bug as a dead mapping entry.
    const auto problems = core::rules_validate(m_rules, &m_roster);
    for (const auto& p : problems) if (lg) lg->warn("rules: {}", p);

    // No status line of its own. A rule is not a thing the user does anything
    // with; what they need to know is which of THEIR cases cannot be read, and
    // that sentence is the maintenance line on the cases page.
    if (!m_caseload.empty()) on_reload_cases();
}

// The clock lives on the UI side. core::Case does date ARITHMETIC and never
// asks what day it is -- a "pure" function that reads the clock isn't pure, and
// "which cases are due" would stop being testable the moment the core could
// answer that itself. The UI knows today; the core knows how to count.
std::string Shell::today() const {
    return Glib::DateTime::create_now_local().format("%Y-%m-%d");
}

// One row of display text. The URL's HOST only, never the full path -- the path
// is the part carrying the name ("/John-Smith/Tennessee/..."), and a screenshot
// of this window is a thing that happens.
std::string Shell::case_row_text(const core::Case& k) const {
    const auto* b = core::roster_find(m_roster, k.broker_id);
    std::string who = b ? b->name : k.broker_id;

    // The host comes from core::url_host now that the intake path needs the
    // same answer -- one parser, so the row and the matcher can never disagree
    // about what site a listing is on.
    const std::string host = core::url_host(k.url);

    std::string line = who + "   [" + core::status_name(k.status) + "]";

    // Provenance is shown ONLY for a removed case, and it is shown plainly,
    // because the difference between "they say so" and "we looked" is the
    // entire reason this app exists.
    if (k.status == core::Status::Removed)
        line += "  (" + std::string(core::provenance_name(k.provenance)) + ")";

    line += "   last check: ";
    if (k.outcome == core::Outcome::Never) {
        line += "never";
    } else {
        line += core::outcome_name(k.outcome);
        if (k.outcome == core::Outcome::Indeterminate)
            line += " (" + std::string(core::reason_name(k.reason)) + ")";
        if (!k.last_attempt.empty()) line += " on " + k.last_attempt;
    }
    if (k.consecutive_failures > 0)
        line += "  [" + std::to_string(k.consecutive_failures) + " failed]";
    // The evidence toward believing it gone, shown next to the evidence
    // against. One clean absence is an event and two is a pattern, and a row
    // that shows only "not found" hides which of those this is.
    if (k.clean_absences > 0)
        line += "  [" + std::to_string(k.clean_absences) + " clean" +
                (k.pasted_absences > 0
                     ? ", " + std::to_string(k.pasted_absences) + " pasted"
                     : "") + "]";
    if (!k.next_check.empty()) line += "   due " + k.next_check;
    line += "   " + host;
    return line;
}

void Shell::on_reload_cases() {
    const std::string file = cases_file();
    std::string err;
    m_caseload = core::caseload_load(file, &err);
    m_caseload_readable = err.empty();
    paint_trend();

    auto lg = log::get(log::Area::Cases);
    if (lg) {
        if (!err.empty()) lg->error("caseload parse failed: {}", err);
        else              lg->info("caseload loaded: {} case(s)", m_caseload.size());
    }

    const auto problems = core::caseload_validate(m_caseload);
    for (const auto& p : problems) if (lg) lg->warn("caseload: {}", p);

    // Per-case logging goes through log_ref() and nothing else. The row text
    // above is for the window; the log gets an id and an outcome.
    for (const auto& k : m_caseload)
        if (lg) lg->debug("{} status={} outcome={}", core::log_ref(k),
                          core::status_name(k.status), core::outcome_name(k.outcome));

    // Which case was selected, by ID rather than by row index: a repaint after
    // a relist has one more row than it started with, and an index would then
    // move the user's selection onto a different listing without telling them.
    std::string was_selected;
    if (auto* sel = m_cases_list.get_selected_row()) {
        const int i = sel->get_index();
        if (i >= 0 && static_cast<std::size_t>(i) < m_caseload.size())
            was_selected = m_caseload[static_cast<std::size_t>(i)].id;
    }

    while (auto* row = m_cases_list.get_row_at_index(0)) m_cases_list.remove(*row);
    for (const auto& k : m_caseload) {
        auto* row = row_label(case_row_text(k));
        m_cases_list.append(*row);
    }

    if (!was_selected.empty()) {
        for (std::size_t i = 0; i < m_caseload.size(); ++i) {
            if (m_caseload[i].id != was_selected) continue;
            if (auto* row = m_cases_list.get_row_at_index(static_cast<int>(i)))
                m_cases_list.select_row(*row);
            break;
        }
    }
    refresh_check_button();
    // Both buttons act on the selection, and the reload may have just restored
    // one -- or failed to, if the case it remembered is gone.
    refresh_compose_button();
    refresh_teach_button();
    refresh_paste_button();
    refresh_reply_button();
    paint_allowance_line();   // it counts due listings

    if (!err.empty()) {
        m_cases_status.set_text("Caseload failed to parse: " + err);
        say(m_cases_exposure, "");
        say(m_cases_maintenance, "");
        say(m_cases_chase, "");
        return;
    }

    if (m_caseload.empty()) {
        // The honest empty state. Discovery is deliberately not automated, so
        // an empty caseload is the correct first-run condition and not an error
        // to apologise for.
        m_cases_status.set_text("No cases yet.");
        say(m_cases_maintenance, "");
        say(m_cases_chase, "");
        say(m_cases_exposure, 
            "Find your own listing in your own browser, then add its URL with + "
            "in the title bar (Ctrl+N). delr does not search brokers for you -- "
            "querying them with your name is a signal to them, not an "
            "observation of them.");
        return;
    }

    const std::string now = today();
    const auto due = core::caseload_due(m_caseload, now);

    int indeterminate = 0;
    for (const auto& k : m_caseload)
        if (k.outcome == core::Outcome::Indeterminate) ++indeterminate;

    std::string status = std::to_string(m_caseload.size()) + " case(s), " +
                         std::to_string(due.size()) + " due as of " + now;
    // Unchecked cases lead the status line rather than hiding in the list. A
    // run where half the checks were blocked must not read as a clean sweep.
    if (indeterminate > 0)
        status += "   --   " + std::to_string(indeterminate) + " unchecked";
    if (!problems.empty())
        status += "   --   " + std::to_string(problems.size()) +
                  " validation problem(s), see log";
    m_cases_status.set_text(status);

    // The roll-up: what of yours is exposed, and on how many live listings.
    const auto by = core::exposure_by_field(m_caseload, false);
    if (by.empty()) {
        say(m_cases_exposure, "No exposed fields recorded on live cases.");
    } else {
        std::string line = "Exposed:";
        for (std::size_t i = 0; i < by.size(); ++i) {
            line += (i ? ",  " : "  ");
            line += std::string(core::field_name(by[i].field)) + " x" +
                    std::to_string(by[i].count);
        }
        say(m_cases_exposure, line);
    }

    // ── The maintenance queue ────────────────────────────────────────────────
    // `caseload_unverifiable()` is the core's own answer to "which of these did
    // we fetch and fail to READ" -- a missing rule, a rotted one, a page that
    // did not fingerprint. Asked rather than recomputed here, because it is
    // the honest denominator behind any count this window prints, and two
    // definitions of "unverifiable" would be one too many.
    //
    // Named by BROKER, not by case: the fix is a rule, and a rule is per
    // broker. A list of case ids would tell the user nothing they can act on.
    // The profile comes FIRST when there isn't one, and that ordering is the
    // point. Without a profile every needle-requiring rule returns NoNeedles,
    // which lands in `caseload_unverifiable` looking exactly like a rotted
    // page rule -- and it is not one. It is the user's own missing half, it is
    // the only entry on this line they can fix themselves, and for six
    // sessions the window blamed the rules for it.
    std::string maintenance;
    if (core::profile_is_empty(m_profile)) {
        maintenance =
            "No profile yet, so delr cannot tell whether a record on a page is "
            "yours -- every check on a per-person listing will come back "
            "unverified rather than clean. Fill in the You page.";
    }

    const auto stuck = core::caseload_unverifiable(m_caseload);
    if (stuck.empty()) {
        say(m_cases_maintenance, maintenance);
    } else {
        std::vector<std::string> who;
        for (const core::Case* k : stuck) {
            const auto* b = core::roster_find(m_roster, k->broker_id);
            const std::string name = b ? b->name : k->broker_id;
            if (std::find(who.begin(), who.end(), name) == who.end())
                who.push_back(name);
        }
        std::string line = std::to_string(stuck.size()) +
                           " listing(s) could be fetched but not read -- ";
        for (std::size_t i = 0; i < who.size(); ++i) line += (i ? ", " : "") + who[i];
        line +=
            ". That is a page rule missing or out of date, not an answer about "
            "the listing: those checks count as unverified and never as gone.";
        if (!maintenance.empty()) line = maintenance + "\n" + line;
        say(m_cases_maintenance, line);
    }

    paint_chase_line(now);
}

// ── The follow-up queue ──────────────────────────────────────────────────────
// Everything here is DERIVED and nothing is stored -- see `core/Chase`. It is
// recomputed on every repaint because the answer is about a day, and a case
// that was waiting yesterday is overdue today with nobody having touched it.
//
// The journal is re-read rather than held as a member. It is the one state file
// that grows and the one another process can be appending to (a `--run-due`
// timer at 3am), so a cached copy is a copy that can be behind the file it is
// about. One pass over a small append-only file is the cheap half of any read
// that follows.
void Shell::paint_chase_line(const std::string& now) {
    const core::Journal j = core::journal_load(journal_file());
    // The row that applies to this user, read at paint time and not held: the
    // You page can be edited while the app is up, and a deadline should stand
    // on the residency they have now. Null is legitimate and common.
    const core::Statute* law = core::statute_for(m_statutes, m_profile.residency);

    const auto rows  = core::chase_all(m_caseload, j, law, now);
    const auto tally = core::chase_tally(rows);
    const auto queue = core::chase_queue(m_caseload, j, law, now);

    if (queue.empty()) {
        // Not silence. A user who has filed and is waiting should be able to
        // see that the app is counting, and one who has filed into a
        // jurisdiction with no law should find that out here rather than in
        // three months.
        std::string line;
        if (tally.waiting > 0)
            line = std::to_string(tally.waiting) +
                   " request(s) inside their deadline.";
        if (tally.answered > 0)
            line += (line.empty() ? "" : "  ") + std::to_string(tally.answered) +
                    " said they have removed the record -- delr has not looked "
                    "yet, and that check is due today.";
        if (tally.untimed > 0)
            line += (line.empty() ? "" : "\n") + std::to_string(tally.untimed) +
                    " request(s) have no deadline: delr has no statute for your "
                    "residency, so there is nothing for them to be late for. "
                    "That is a gap in delr's table, not a fact about your rights.";
        say(m_cases_chase, line);
        return;
    }

    // Worst first, and named by BROKER rather than by case id, for the reason
    // the maintenance line is: the next act is a letter to a company, and a
    // list of slugs tells the user nothing they can do.
    std::string line;
    const auto who = [this](const core::Case* k) {
        const auto* b = core::roster_find(m_roster, k->broker_id);
        return b ? b->name : k->broker_id;
    };

    if (tally.contradicted > 0) {
        // The sentence this program was built to print, and it leads. Burying
        // it under a stack of routine overdue rows would hide the one event
        // that is evidence of bad faith rather than of slowness.
        line = std::to_string(tally.contradicted) +
               " said they removed your record and the page still lists you:";
        for (const auto& r : queue) {
            if (r.chase.standing != core::Standing::Contradicted) continue;
            line += "  " + who(r.c) + " (said " + r.chase.answered_on +
                    ", seen " + r.chase.contradicted_on + ")";
        }
    }

    if (tally.overdue > 0) {
        if (!line.empty()) line += "\n";
        line += std::to_string(tally.overdue) + " past their deadline:";
        for (const auto& r : queue) {
            if (r.chase.standing != core::Standing::Overdue) continue;
            line += "  " + who(r.c) + " (" + std::to_string(-r.chase.days_left) +
                    " days over)";
        }
    }

    if (tally.stalled > 0) {
        if (!line.empty()) line += "\n";
        line += std::to_string(tally.stalled) +
                " waiting on YOU to prove who you are -- not a refusal, and "
                "nothing moves until you answer.";
    }

    if (tally.refused > 0) {
        if (!line.empty()) line += "\n";
        line += std::to_string(tally.refused) +
                " said no. Some of those answers are correct -- a consumer "
                "report is outside the deletion right -- and delr keeps "
                "checking the page either way.";
    }

    say(m_cases_chase, line);
}

// ── Exposure over time ───────────────────────────────────────────────────────
// Painted when the page is shown and whenever the caseload is reloaded. Both,
// because the answer is about a day and the window can stay open past one.
void Shell::paint_trend() {
    while (auto* w = m_trend_months.get_first_child()) m_trend_months.remove(*w);
    while (auto* row = m_trend_list.get_row_at_index(0)) m_trend_list.remove(*row);
    m_trend_details.set_visible(false);
    m_trend_months.set_visible(false);
    m_trend_list.set_visible(false);

    // An unreadable caseload loads as an empty one, and "nothing lists you" is
    // the worst sentence this page could print by mistake.
    if (!m_caseload_readable) {
        m_trend_headline.set_text("The caseload could not be read, so there is "
                                  "nothing to measure. See the log.");
        return;
    }

    std::string jerr;
    int skipped = 0;
    const core::Journal j = core::journal_load(journal_file(), &jerr, &skipped);
    const core::Trend t = core::trend_for(m_caseload, j, today());

    m_trend_headline.set_text(core::trend_headline(t));
    if (auto lg = log::get(log::Area::Cases))
        lg->debug("trend: listed={} sites={} down={} direction={}", t.listed,
                  t.sites, t.down, core::direction_name(t.direction));

    std::string text;
    for (const auto& line : core::trend_details(t))
        text += (text.empty() ? "" : "\n") + line;
    if (t.spans.empty())
        text = "Add a listing with + in the title bar, and delr will count it "
               "here from that day on.";
    if (!jerr.empty() || skipped > 0)
        text += "\nPart of the history file could not be read, so removals and "
                "dates may be missing from these figures.";
    m_trend_details.set_text(text);
    m_trend_details.set_visible(true);

    if (!t.months.empty()) {
        const char* heads[] = {"Month", "Sites", "Listings", "Found",
                               "Came back", "Confirmed down"};
        for (int i = 0; i < 6; ++i)
            m_trend_months.attach(*cell(heads[i], true, i > 0), i, 0);
        // Newest first: the row a person came to read is this month's.
        int r = 1;
        for (auto it = t.months.rbegin(); it != t.months.rend(); ++it, ++r) {
            const int n[] = {it->sites, it->listed, it->found, it->returned, it->down};
            m_trend_months.attach(
                *cell(it->label + (it->partial ? " so far" : ""), false, false), 0, r);
            for (int i = 0; i < 5; ++i)
                m_trend_months.attach(*cell(std::to_string(n[i]), false, true), i + 1, r);
        }
        m_trend_months.set_visible(true);
    }

    for (const auto& s : t.spans) {
        const auto* b = core::roster_find(m_roster, s.broker_id);
        m_trend_list.append(*row_label((b ? b->name : s.broker_id) + ":  " +
                                     core::span_text(s)));
    }
    m_trend_list.set_visible(!t.spans.empty());
}

// A row was picked, or unpicked. What hangs off it is whether the two buttons
// have anything to act on -- and they answer that question differently: see
// `refresh_compose_button`.
void Shell::on_case_selected() {
    refresh_check_button();
    refresh_compose_button();
    refresh_teach_button();
    refresh_paste_button();
    refresh_reply_button();
}

// ── Intake ───────────────────────────────────────────────────────────────────

void Shell::on_add_case() {
    // Both tables go in by value; the dialog works from a snapshot and hands
    // back a case. It never touches the file.
    m_add_dialog.open(*this, m_roster, m_caseload, today());
}

void Shell::on_case_committed(core::Case fresh) {
    auto lg = log::get(log::Area::Cases);

    // The dialog minted the id against the snapshot it was given. The live
    // caseload is the authority, and it may have moved underneath -- a reload
    // while the dialog was open, a second window later. Re-mint on collision
    // rather than refusing the user's work.
    if (core::caseload_find(m_caseload, fresh.id)) {
        const std::string was = fresh.id;
        fresh.id = core::next_case_id(m_caseload, fresh.broker_id, today());
        if (lg) lg->warn("intake: id {} was taken, minted {}", was, fresh.id);
    }

    if (!core::caseload_commit(m_caseload, fresh)) {
        if (lg) lg->error("intake: commit refused for {}", core::log_ref(fresh));
        m_cases_status.set_text("Could not add that case -- see the log.");
        return;
    }

    // The caseload's directory may not exist yet (DELR_CASES can point
    // anywhere). Creating it is path work, so it is UI-side, like resolving it.
    const std::string file = cases_file();
    std::error_code ec;
    std::filesystem::create_directories(Glib::path_get_dirname(file), ec);

    if (!core::caseload_save(file, m_caseload)) {
        // The case is in memory but not on disk. Say so plainly: a silent
        // failure here loses the one thing the user just did by hand.
        if (lg) lg->error("intake: save failed");
        m_cases_status.set_text("Added, but the caseload could not be saved -- see the log.");
        return;
    }
    if (lg) lg->info("intake: committed {}, caseload now {} case(s)",
                     core::log_ref(fresh), m_caseload.size());

    // The history's first line about this listing. Written AFTER the caseload
    // saved, deliberately: an "opened" entry for a case that never made it to
    // disk would be the journal claiming something the app cannot show.
    core::Entry opened = core::entry_opened(fresh, today());
    std::string note;
    if (!record_entry(opened))
        note = "  (Added, but the history could not be written -- see the log.)";

    // Repaint FROM DISK rather than from memory: the reload proves the write
    // round-tripped, and the trace and the window then agree by construction
    // instead of by assumption.
    on_reload_cases();
    if (!note.empty()) m_cases_status.set_text(m_cases_status.get_text() + note);
    m_stack.set_visible_child(m_cases_page);
}

// ── The tunnel policy ────────────────────────────────────────────────────────

// Same shape as the two above, third table. Unlike the roster and like the
// caseload this file is PII -- it holds `naked_exit` -- and the pump writes it
// 0600 for that reason. Path resolution stays here because path resolution is
// the UI's job, which is the same seam that keeps the clock out of the core.
// The absolute-path dance this used to do is gone with the relative default
// that made it necessary: `paths::egress_file` is absolute or it is empty, and
// empty means there is no home to write to, which is a refusal rather than
// something to paper over with the working directory.
std::string Shell::egress_file() const  { return paths::egress_file(); }

// ── The run history ──────────────────────────────────────────────────────────


// ── The law table ────────────────────────────────────────────────────────────
// The third asset, loaded once beside the roster and the rules. It has no
// status line: which law applies is a fact about the USER, so the place it
// surfaces is the compose window, next to the request it is or is not standing
// on. A count of rows in a table means nothing to anybody.
void Shell::on_reload_statutes() {
    std::string err;
    m_statutes = core::statutes_load(paths::statutes_file(), &err);

    auto lg = log::get(log::Area::Cases);
    if (lg) {
        if (!err.empty()) lg->error("statutes parse failed: {}", err);
        else              lg->info("statutes loaded: {} row(s)", m_statutes.size());
    }
    for (const auto& p : core::statutes_validate(m_statutes))
        if (lg) lg->warn("statutes: {}", p);
}

// ── Teaching ─────────────────────────────────────────────────────────────────
// The maintenance queue stops being a list of complaints and becomes a list of
// things a person can do something about. `caseload_unverifiable()` has printed
// "these listings could be fetched and not read" since s13, and until this
// button the only answer to it was a terminal.

void Shell::refresh_teach_button() {
    const bool selected = m_cases_list.get_selected_row() != nullptr;
    if (m_teach_action) m_teach_action->set_enabled(selected);

    // Gated like `Compose request` and NOT like `Check now`: teaching opens no
    // socket. The whole point of the window is that the page arrives on the
    // clipboard, which is also why it is the one thing a user can still do for
    // a broker that walls the tunnel outright.
    m_teach_button.set_tooltip_text(
        selected ? "Show delr what this broker's page says when a listing is "
                   "there, and when it is gone."
                 : "Pick a case below first.");
}

void Shell::on_teach() {
    auto* row = m_cases_list.get_selected_row();
    if (!row) return;
    const int i = row->get_index();
    if (i < 0 || static_cast<std::size_t>(i) >= m_caseload.size()) return;

    // The broker comes from the selected case, and the dropdown lets it be
    // changed -- this window is also the way to teach a broker no case has
    // pointed at yet.
    //
    // The MERGED table goes in, so re-teaching starts from whatever rule is
    // actually in force rather than from the shipped one it may already have
    // replaced. The needles go in because they are what `teach_marker_problem`
    // refuses against; they are PII and they live in that window only while it
    // is open.
    m_teach_dialog.open(*this, m_roster, m_rules,
                        m_caseload[static_cast<std::size_t>(i)].broker_id,
                        core::needles_for(m_profile), today());
}

void Shell::on_rule_taught(core::PageRule p) {
    auto lg = log::get(log::Area::Cases);

    // Written to the AUTHORED file only. Saving the merged table here would
    // copy every shipped rule into the user's own file and freeze it there --
    // the next update would ship a fix that never took effect, and nobody
    // would be able to see why.
    core::rules_upsert(m_rules_local, p);

    std::string err;
    if (!paths::ensure_state_dir(&err)) {
        if (lg) lg->error("teach: no state directory: {}", err);
        m_check_state.set_text(
            "That rule could NOT be saved: " + err +
            "  It is still in effect for this run only.");
        m_rules = core::rules_merge(core::rules_load(rules_file()), m_rules_local);
        return;
    }

    if (!core::rules_save(rules_local_file(), m_rules_local)) {
        if (lg) lg->error("teach: save failed");
        m_check_state.set_text(
            "That rule could NOT be saved -- see the log. It is still in effect "
            "for this run only.");
        m_rules = core::rules_merge(core::rules_load(rules_file()), m_rules_local);
        return;
    }

    if (lg) lg->info("teach: rule for {} saved ({} authored rule(s))",
                     p.broker_id, m_rules_local.size());

    // Re-read from disk rather than trusting the copy in hand, as the intake
    // and check paths do: the reload proves the write round-tripped, so what
    // the next check runs and what is in the file agree by construction.
    on_reload_rules();

    const core::Broker* b = core::roster_find(m_roster, p.broker_id);
    const std::string who = b ? b->name : p.broker_id;
    m_check_state.set_text(
        who + ": rule saved. Checks against this broker can now read the page "
              "-- run one to see what it says." +
        (core::rules_find(m_rules, p.broker_id) ? ""
             : "  (It did not come back out of the file, though -- see the log.)"));
}

// ── A pasted page ────────────────────────────────────────────────────────────
// The check for a site that turns delr's fetch away. Nothing leaves this
// machine, so it is a handler and not work.

void Shell::refresh_paste_button() {
    const core::PageRule* rule = nullptr;
    bool selected = false;
    if (auto* row = m_cases_list.get_selected_row()) {
        const int i = row->get_index();
        if (i >= 0 && static_cast<std::size_t>(i) < m_caseload.size()) {
            selected = true;
            rule = core::rules_find(
                m_rules, m_caseload[static_cast<std::size_t>(i)].broker_id);
        }
    }
    const bool readable = rule && core::rule_verifiable(rule);
    if (m_paste_action) m_paste_action->set_enabled(readable);

    m_paste_button.set_tooltip_text(
        readable    ? "Paste the listing's page from your browser and delr will "
                      "read it. Nothing is sent."
        : !selected ? "Pick a case below first."
        : rule      ? "This broker publishes no page to check."
                    : "delr can't read this broker's page yet. Use “Teach the "
                      "page” first.");
}

void Shell::on_paste() {
    auto* row = m_cases_list.get_selected_row();
    if (!row) return;
    const int i = row->get_index();
    if (i < 0 || static_cast<std::size_t>(i) >= m_caseload.size()) return;
    const core::Case& k = m_caseload[static_cast<std::size_t>(i)];

    const core::PageRule* rule = core::rules_find(m_rules, k.broker_id);
    if (!rule) return;
    const core::Broker* b = core::roster_find(m_roster, k.broker_id);
    m_paste_dialog.open(*this, b ? b->name : k.broker_id, k, *rule,
                        core::needles_for(m_profile), today());
}

void Shell::on_page_pasted(std::string case_id, core::PageVerdict v) {
    if (!core::pasted_verdict_counts(v)) return;
    auto lg = log::get(log::Area::Cases);

    // By id, not by the index the window was opened from. Same reasoning as
    // `on_check_done`.
    std::size_t at = m_caseload.size();
    for (std::size_t i = 0; i < m_caseload.size(); ++i)
        if (m_caseload[i].id == case_id) { at = i; break; }
    if (at == m_caseload.size()) {
        m_check_state.set_text(
            "That case is no longer in the caseload, so nothing was recorded.");
        return;
    }

    const auto* b = core::roster_find(m_roster, m_caseload[at].broker_id);
    const std::string who = b ? b->name : m_caseload[at].broker_id;
    const int recheck = b ? b->recheck_days : 45;

    const core::Status was = m_caseload[at].status;
    const int had = m_caseload[at].clean_absences;
    m_caseload[at] = core::apply_pasted(m_caseload[at], v, today(), recheck);

    core::Entry e = core::entry_pasted(m_caseload[at], today());
    bool kept = record_entry(e);

    std::string news;
    if (v == core::PageVerdict::Absent && m_caseload[at].clean_absences == had)
        news = "  That is the same day as the last look, so it does not count "
               "as a second one.";
    settle_case(at, was, recheck, news, kept);

    if (lg) lg->info("pasted: case:{} {} -> {}", case_id,
                     core::page_verdict_name(v),
                     core::outcome_name(m_caseload[at].outcome));

    const std::string file = cases_file();
    std::error_code ec;
    std::filesystem::create_directories(Glib::path_get_dirname(file), ec);
    const std::string said = core::pasted_verdict_text(v);
    if (!core::caseload_save(file, m_caseload)) {
        if (lg) lg->error("pasted: save failed");
        m_check_state.set_text(who + ": " + said +
                               "  This result could NOT be saved — see the log.");
        return;
    }

    on_reload_cases();
    m_check_state.set_text(who + ": " + said + news +
        (kept ? "" : "  (The history could not be written — see the log.)"));
}

// ── Filing ───────────────────────────────────────────────────────────────────
// Opening the window sends nothing. What leaves is what the user sends from it.

void Shell::refresh_compose_button() {
    const bool selected = m_cases_list.get_selected_row() != nullptr;
    if (m_compose_action) m_compose_action->set_enabled(selected);

    // Deliberately NOT gated on the tunnel, unlike its neighbour. A check is a
    // request that leaves through an exit; a draft is a piece of text. Greying
    // this out because the VPN is unconfigured would be the app refusing to
    // write a letter over a network setting the letter never uses.
    m_compose_button.set_tooltip_text(
        selected ? "Draft an opt-out request for the selected listing."
                 : "Pick a case below first.");
}

void Shell::on_compose() {
    auto* row = m_cases_list.get_selected_row();
    if (!row) return;
    const int i = row->get_index();
    if (i < 0 || static_cast<std::size_t>(i) >= m_caseload.size()) return;
    const core::Case& k = m_caseload[static_cast<std::size_t>(i)];

    const core::Broker* b = core::roster_find(m_roster, k.broker_id);
    if (!b) {
        // A case whose broker is not in the roster cannot be addressed at all,
        // and the compose window would have nothing to put in its "to" line.
        // Said here rather than shown as an empty request.
        m_check_state.set_text(
            "That case names a broker that is not in the roster, so there is "
            "nowhere to address a request. Reload the roster, or check the "
            "case's broker id.");
        return;
    }

    // Read from the PROFILE at compose time rather than held as a member: the
    // You page can be edited while the app is up, and a request should stand
    // on the residency the user has now.
    const core::Statute* law = core::statute_for(m_statutes, m_profile.residency);

    // Sending again is allowed and should never be a surprise.
    std::string before;
    const core::Journal j = core::journal_load(journal_file());
    const std::string open_on = core::mail_unresolved_on(j, k.id);
    if (!open_on.empty())
        before = "delr tried to send an email about this listing on " + open_on +
                 " and could not tell whether it went. Look in the mailbox's Sent "
                 "folder before sending again.";
    else if (const std::string on = core::journal_filed_on(j, k.id); !on.empty())
        before = "A request about this listing already went out on " + on + ".";
    m_compose_dialog.open(*this, m_profile, *b, k, law, today(), m_mail, before);
}

// The user says they sent it. delr did not send anything and cannot witness a
// send, so what goes on the record is exactly that: a person's claim, dated,
// with the channel they used.
void Shell::on_request_filed(std::string case_id, core::Method channel) {
    auto lg = log::get(log::Area::Cases);

    // By id, not by the index the dialog was opened from -- the caseload can
    // have moved while the window was up. Same reasoning as `on_check_done`.
    const std::string& id = case_id;
    std::size_t at = m_caseload.size();
    for (std::size_t i = 0; i < m_caseload.size(); ++i)
        if (m_caseload[i].id == id) { at = i; break; }
    if (at == m_caseload.size()) {
        m_check_state.set_text(
            "That case is no longer in the caseload, so nothing was recorded.");
        return;
    }

    const core::Status was = m_caseload[at].status;
    m_caseload[at] = core::apply_filed(m_caseload[at], today());

    // Two rows, not one. The ACT and its CONSEQUENCE are separate facts and
    // the journal's whole value is showing them as two -- the same reason a
    // promotion does not rewrite the check that caused it.
    bool kept = true;
    core::Entry filed = core::entry_filed(m_caseload[at], channel, today());
    kept = record_entry(filed);
    if (m_caseload[at].status != was) {
        core::Entry moved = core::entry_changed(m_caseload[at], was,
                                                m_caseload[at].status, today());
        if (!record_entry(moved)) kept = false;
    }

    if (lg) lg->info("filed: case:{} by {}", id, core::method_name(channel));

    const std::string file = cases_file();
    std::error_code ec;
    std::filesystem::create_directories(Glib::path_get_dirname(file), ec);
    if (!core::caseload_save(file, m_caseload)) {
        if (lg) lg->error("filed: save failed");
        m_check_state.set_text(
            "Recorded that you sent it, but the caseload could NOT be saved — "
            "see the log.");
        return;
    }

    on_reload_cases();

    // The sentence the two new tables produce together, and neither alone: the
    // date came off the history, the number came off the statute.
    std::string due;
    const core::Statute* law = core::statute_for(m_statutes, m_profile.residency);
    if (law) {
        const core::Journal j = core::journal_load(journal_file());
        const std::string on = core::journal_filed_on(j, id);
        const std::string by = core::statute_due(*law, on);
        if (!by.empty())
            due = "  Under " + law->name + " they owe you an answer by " + by + ".";
    }

    m_check_state.set_text(
        "Recorded: you sent a request to " +
        (core::roster_find(m_roster, m_caseload[at].broker_id)
             ? core::roster_find(m_roster, m_caseload[at].broker_id)->name
             : m_caseload[at].broker_id) +
        " by " + core::method_name(channel) + " on " + today() + "." + due +
        (kept ? "" : "  (The history could not be written — see the log.)"));
}

// ── The other end of the letter ──────────────────────────────────────────────

void Shell::on_reply() {
    auto* row = m_cases_list.get_selected_row();
    if (!row) return;
    const int i = row->get_index();
    if (i < 0 || static_cast<std::size_t>(i) >= m_caseload.size()) return;
    const core::Case& k = m_caseload[static_cast<std::size_t>(i)];

    // The broker is for the window's own sentences only -- unlike Compose,
    // nothing here is addressed to them -- so a missing roster row is not
    // fatal. An empty Broker prints the id, which is worse than a name and
    // better than refusing to record a reply that actually arrived.
    const core::Broker* b = core::roster_find(m_roster, k.broker_id);
    core::Broker fallback;
    fallback.id = k.broker_id;

    const core::Statute* law = core::statute_for(m_statutes, m_profile.residency);
    m_reply_dialog.open(*this, b ? *b : fallback, k, law, today());
}

// They wrote back. delr cannot read the user's mail and cannot witness a
// reply, so what goes on the record is exactly that: a person's claim, dated,
// with what was said and on what ground. Same standing as `on_request_filed`,
// same shape, and deliberately so -- the two halves of a correspondence should
// not be recorded by two different kinds of act.
void Shell::on_reply_recorded(std::string case_id, core::Answer a,
                              core::Refusal r) {
    auto lg = log::get(log::Area::Cases);

    // By id, not by the index the dialog was opened from. Same reasoning as
    // `on_request_filed` and `on_check_done`.
    std::size_t at = m_caseload.size();
    for (std::size_t i = 0; i < m_caseload.size(); ++i)
        if (m_caseload[i].id == case_id) { at = i; break; }
    if (at == m_caseload.size()) {
        m_check_state.set_text(
            "That case is no longer in the caseload, so nothing was recorded.");
        return;
    }

    const core::Status was = m_caseload[at].status;
    m_caseload[at] = core::apply_replied(m_caseload[at], a, r, today());

    // The ACT and its CONSEQUENCE, two rows. The reply row goes in even when
    // the case did not move -- an acknowledgement and an extension leave the
    // case byte-identical, and it is precisely that pair a broker running out
    // the clock is exploiting. `entry_replied` takes the answer loose for this
    // reason: reading it back off the case would record both as the same
    // event.
    core::Entry said_so = core::entry_replied(m_caseload[at], a, r, today());
    bool kept = record_entry(said_so);
    if (m_caseload[at].status != was) {
        core::Entry moved = core::entry_changed(m_caseload[at], was,
                                                m_caseload[at].status, today());
        if (!record_entry(moved)) kept = false;
    }

    if (lg) lg->info("replied: case:{} {} {}", case_id, core::answer_name(a),
                     core::refusal_name(r));

    const std::string file = cases_file();
    std::error_code ec;
    std::filesystem::create_directories(Glib::path_get_dirname(file), ec);
    if (!core::caseload_save(file, m_caseload)) {
        if (lg) lg->error("replied: save failed");
        m_check_state.set_text(
            "Recorded the reply, but the caseload could NOT be saved — see the "
            "log.");
        return;
    }

    on_reload_cases();

    // What the app now believes, in one sentence, so the trace and the eyes
    // have the same thing to agree about.
    const std::string name =
        core::roster_find(m_roster, m_caseload[at].broker_id)
            ? core::roster_find(m_roster, m_caseload[at].broker_id)->name
            : m_caseload[at].broker_id;
    std::string said;
    switch (a) {
        case core::Answer::Acknowledged:
            said = " acknowledged your request. The clock keeps running.";
            break;
        case core::Answer::Extended:
            said = " is taking the extra time the law allows. The deadline moved.";
            break;
        case core::Answer::Verification:
            said = " wants you to prove who you are. Nothing moves until you do.";
            break;
        case core::Answer::Confirmed:
            said = " says the record is gone. delr has not agreed — this case is "
                   "due for a check today, and that check is the point.";
            break;
        case core::Answer::Refused:
            said = " said no. delr will keep checking the page anyway.";
            break;
        default:
            said = ".";
            break;
    }
    m_check_state.set_text("Recorded on " + today() + ": " + name + said +
                           (kept ? "" : "  (The history could not be written — "
                                        "see the log.)"));
}

void Shell::refresh_reply_button() {
    auto* row = m_cases_list.get_selected_row();
    bool filed = false;
    if (row) {
        const int i = row->get_index();
        if (i >= 0 && static_cast<std::size_t>(i) < m_caseload.size()) {
            const core::Case& k = m_caseload[static_cast<std::size_t>(i)];
            // The only gate on this row that reads the CASE and not just the
            // selection. `apply_replied` refuses anything not at Requested or
            // Refused, and a button that opens a window whose Record does
            // nothing is worse than a button that is off.
            filed = (k.status == core::Status::Requested ||
                     k.status == core::Status::Refused);
        }
    }
    if (m_reply_action) m_reply_action->set_enabled(filed);

    m_reply_button.set_tooltip_text(
        filed ? "Write down what they wrote back. delr cannot read your mail."
              : "Nothing has been sent on this listing yet, so there is no "
                "reply to record. Compose a request first.");
}

std::string Shell::journal_file() const { return paths::journal_file(); }

bool Shell::record_entry(core::Entry& e) {
    const std::string file = journal_file();
    if (file.empty()) return false;   // no state dir: paths refused, not us

    std::error_code ec;
    std::filesystem::create_directories(Glib::path_get_dirname(file), ec);

    if (!core::journal_record(file, e)) {
        auto lg = log::get(log::Area::Cases);
        // The entry itself never reaches the log -- `core::log_ref(Entry)`
        // carries a seq, a kind and a case id and nothing else, which is the
        // same discipline every other write in this program observes.
        if (lg) lg->error("journal: {} could not be written", core::log_ref(e));
        return false;
    }
    return true;
}
std::string Shell::profile_file() const { return paths::profile_file(); }

// ─────────────────────────────────────────────────────────────────────────────
// The profile
//
// Load paints the form; save reads it, validates, writes, and then RELOADS --
// the same round-trip discipline the caseload and the egress policy use, so
// what is on screen is what is on disk rather than what the handler believed it
// wrote.
//
// Nothing here parses. `core::terms_parse` decides what a term is, and this
// file hands it text. The one thing that looks like parsing is the birth year,
// and even that only asks whether the box is a number -- the range check is the
// validator's, in core, where it can be exercised.
// ─────────────────────────────────────────────────────────────────────────────
void Shell::on_reload_profile() {
    std::string err;
    m_profile = core::profile_load(profile_file(), &err);

    auto lg = log::get(log::Area::App);
    if (lg) {
        if (!err.empty()) lg->error("profile parse failed: {}", err);
        // COUNTS, never values. `profile_log_ref` exists so the safe thing is
        // the easy thing -- see its header.
        else              lg->info("{}", core::profile_log_ref(m_profile));
    }

    m_profile_name.set_text(m_profile.full_name);
    m_profile_contact.set_text(m_profile.contact_email);
    m_profile_year.set_text(m_profile.birth_year > 0
                                ? std::to_string(m_profile.birth_year)
                                : std::string());
    m_profile_aka.set_text(core::terms_join(m_profile.also_known_as));
    m_profile_emails.set_text(core::terms_join(m_profile.emails));
    m_profile_phones.set_text(core::terms_join(m_profile.phones));
    m_profile_usernames.set_text(core::terms_join(m_profile.usernames));
    m_profile_places.set_text(core::terms_join(m_profile.places));
    // Painted as the region alone -- the user typed "TN" and should see "TN",
    // not the "US-" the join key carries. `jurisdiction_normalize` puts it
    // back on the way in.
    m_profile_residency.set_text(core::jurisdiction_region(m_profile.residency));

    if (!err.empty()) {
        m_profile_status.set_text("The profile file could not be read: " + err);
    } else {
        const auto problems = core::profile_validate(m_profile);
        std::string line = core::profile_summary(m_profile);

        // ── What this profile is WORTH when filing ──────────────────────────
        // Said here rather than in `profile_summary`, which is pure and knows
        // nothing about the statute table -- and said at all because the
        // difference between a demand and a request is invisible otherwise,
        // and a user would only discover it in the compose window with a
        // letter already in front of them.
        if (m_profile.residency.empty()) {
            line += "\nNo residency set, so requests ask rather than demand. "
                    "Most brokers honour a plain request; none of them owe you "
                    "an answer by a date.";
        } else if (const core::Statute* law =
                       core::statute_for(m_statutes, m_profile.residency)) {
            line += "\nRequests can be filed under " + law->name;
            if (law->respond_days > 0)
                line += ", which gives them " + std::to_string(law->respond_days) +
                        " days to answer";
            line += ".";
        } else {
            line += "\ndelr has no deletion law on file for " +
                    core::jurisdiction_region(m_profile.residency) +
                    ", so requests ask rather than demand.";
        }

        for (const std::string& p : problems) line += "\n" + p;
        m_profile_status.set_text(line);
    }

    // The cases page's account of what a check can currently prove depends on
    // this, so it repaints -- but only once there is a caseload to repaint.
    if (!m_caseload.empty()) on_reload_cases();
}

void Shell::on_save_profile() {
    core::Profile p;
    p.full_name     = m_profile_name.get_text();
    p.contact_email = m_profile_contact.get_text();
    p.also_known_as = core::terms_parse(m_profile_aka.text());
    p.emails        = core::terms_parse(m_profile_emails.text());
    p.phones        = core::terms_parse(m_profile_phones.text());
    p.usernames     = core::terms_parse(m_profile_usernames.text());
    p.places        = core::terms_parse(m_profile_places.text());
    p.note          = m_profile.note;   // not on the form yet; not destroyed by it
    // Normalised at the surface, and an unrecognised entry comes back EMPTY
    // rather than guessed -- which lands on "no statute", the safe answer.
    // The validator complains about the shape separately, so a typo is told
    // about rather than silently swallowed.
    p.residency     = core::jurisdiction_normalize(m_profile_residency.get_text());
    if (p.residency.empty() && !m_profile_residency.get_text().empty())
        p.residency = m_profile_residency.get_text();   // let the validator speak

    // A blank box is 0 -- "not given" -- and anything else is whatever the user
    // typed, handed to the validator UNCHANGED. Coercing "84" to 1984 here
    // would be the surface making a judgement, and it would be wrong for
    // somebody born in 1884.
    {
        const std::string y = m_profile_year.get_text();
        p.birth_year = 0;
        if (!y.empty()) {
            try { p.birth_year = std::stoi(y); }
            catch (const std::exception&) { p.birth_year = -1; }  // caught below
        }
    }

    const auto problems = core::profile_validate(p);
    auto lg = log::get(log::Area::App);
    if (!problems.empty()) {
        // REFUSED, not saved-with-warnings. Two of these guard invariants the
        // rest of the app will lean on -- an opt-out filed from an address the
        // profile never listed is a request that bounces into a mailbox nobody
        // reads -- and a validator whose complaints can be ignored is a
        // validator that will be.
        std::string line = "Not saved:";
        for (const std::string& e : problems) line += "\n" + e;
        m_profile_status.set_text(line);
        if (lg) lg->warn("profile not saved: {} problem(s)", problems.size());
        return;
    }

    std::string perr;
    if (!paths::ensure_state_dir(&perr)) {
        m_profile_status.set_text("Not saved. " + perr);
        if (lg) lg->error("profile save: {}", perr);
        return;
    }
    if (!core::profile_save(profile_file(), p)) {
        m_profile_status.set_text(
            "The profile could not be written — see the log.");
        if (lg) lg->error("profile save failed");
        return;
    }
    if (lg) lg->info("profile saved: {}", core::profile_log_ref(p));

    // Repaint FROM DISK. The reload proves the write round-tripped, so the
    // trace and the window agree by construction rather than by assumption.
    on_reload_profile();
}

void Shell::on_reload_egress() {
    std::string err;
    m_egress = core::egress_policy_load(egress_file(), &err);

    const auto problems = core::egress_policy_validate(m_egress);
    // The validator's answer, cached for the check button. Whether a check may
    // be OFFERED is the same question as whether the policy is coherent, and
    // that question already has an owner.
    m_egress_ok = err.empty() && problems.empty();

    // The pristine state: nothing has ever been configured. Distinguished from
    // "configured, and wrong" because they are different events and want
    // different levels -- a first launch is not a warning, and a policy that
    // used to work and no longer validates is.
    const bool untouched = m_egress.interface_name.empty() &&
                           m_egress.dns == core::DnsMode::Unset &&
                           m_egress.accepted_exits.empty() &&
                           m_egress.naked_exit.empty() &&
                           // s9's other half of the baseline. A user who
                           // recorded their lookups and nothing else has
                           // configured something, and logging that as a first
                           // launch would file a real state under "pristine".
                           m_egress.naked_resolvers.empty();

    auto lg = log::get(log::Area::App);
    if (lg) {
        if (!err.empty()) {
            lg->error("egress policy parse failed: {}", err);
        } else if (untouched) {
            lg->info("egress policy: none saved yet, so nothing will be checked");
        } else {
            // NOT `egress_log_ref` with a verdict here. That function pairs an
            // interface with a JUDGMENT, and nothing has been judged at load
            // time -- passing `Pass` to fill the slot printed "egress:-/pass"
            // over a policy that refuses everything, which is the one thing a
            // log in this program must never do. The interface name and the
            // mode are both safe to say; neither is an address.
            lg->info("egress policy loaded: interface={} lookups={} problems={}",
                     m_egress.interface_name.empty() ? "-" : m_egress.interface_name,
                     core::dns_mode_name(m_egress.dns), problems.size());
        }
    }

    // The validator already says "egress: " at the front of every line. The
    // area tag is on the left of the log line as well, so a second prefix here
    // made it "egress: egress: ...".
    if (lg && !untouched)
        for (const auto& p : problems) lg->warn("{}", p);

    refresh_check_button();
    paint_allowance_line();   // it says when the tunnel is what is missing

    if (!err.empty()) {
        m_egress_status.set_text("Tunnel settings failed to parse — see the log.");
    } else if (problems.empty()) {
        m_egress_status.set_text(
            "Tunnel: configured. Checks will run a preflight first and refuse "
            "if it does not pass.");
    } else if (untouched) {
        // The honest first-run state, and not an error to apologise for: a
        // policy nobody has written is a policy that allows nothing, which is
        // the safe reading of "I don't know".
        m_egress_status.set_text(
            "Tunnel: not set up yet, so nothing will be checked. Open “Tunnel "
            "and privacy” in the menu — checks go out through a tunnel or they "
            "do not go out at all.");
    } else {
        m_egress_status.set_text(
            "Tunnel: " + std::to_string(problems.size()) +
            " thing(s) still to sort out before anything can be checked. See "
            "“Tunnel and privacy” in the menu.");
    }
}

void Shell::on_egress_settings() { m_egress_dialog.open(*this, m_egress); }

void Shell::on_egress_saved(core::EgressPolicy p) {
    m_egress = std::move(p);

    const std::string file = egress_file();
    std::error_code ec;
    std::filesystem::create_directories(Glib::path_get_dirname(file), ec);

    auto lg = log::get(log::Area::App);
    if (!core::egress_policy_save(file, m_egress)) {
        if (lg) lg->error("egress policy save failed");
        m_egress_status.set_text(
            "Tunnel settings could not be saved — see the log.");
        return;
    }
    if (lg) lg->info("egress policy saved");

    // Repaint FROM DISK, exactly as the caseload does: the reload proves the
    // write round-tripped, so the trace and the window agree by construction
    // rather than by assumption.
    on_reload_egress();
}

// ── What delr may do on its own ──────────────────────────────────────────────

void Shell::on_allowance_settings() {
    m_allowance_dialog.open(*this, m_allowance, Glib::DateTime::create_now_utc().to_unix(),
                            core::mail_settings_validate(m_mail).empty());
}

// ── The mailbox ──────────────────────────────────────────────────────────────

void Shell::on_mail_settings() { m_mail_dialog.open(*this, m_mail, m_profile); }

void Shell::on_reload_mail() {
    std::string err;
    m_mail = core::mail_settings_load(paths::mail_file(), &err);
    if (auto lg = log::get(log::Area::App)) {
        if (!err.empty()) lg->error("mailbox settings parse failed: {}", err);
        else lg->info("mailbox: {}", core::mail_settings_validate(m_mail).empty()
                                         ? "set up" : "none");
    }
}

void Shell::on_mail_saved(core::MailSettings s) {
    if (!core::mail_settings_save(paths::mail_file(), s)) {
        if (auto lg = log::get(log::Area::App)) lg->error("mailbox save failed");
        m_mail = core::MailSettings{};
        m_mail_dialog.show_result("The settings could not be saved — see the log.");
        return;
    }
    on_reload_mail();
    paint_allowance_line();
    if (core::mail_settings_validate(m_mail).empty())
        m_mail_dialog.show_result("Saved. Send yourself a test to check it works.");
}

void Shell::on_mail_test() {
    core::OutMail m;
    m.route.from = m.route.to = m_mail.address;
    m.subject    = "delr test";
    m.body       = "delr can send from this mailbox.\n";
    start_mail(nullptr, core::MailKind::None, m, false);
}

void Shell::on_send_request(std::string case_id, core::OutMail m) {
    const core::Case* k = core::caseload_find(m_caseload, case_id);
    if (!k) {
        m_check_state.set_text(
            "That case is no longer in the caseload, so nothing was sent.");
        return;
    }
    start_mail(k, core::MailKind::Request, std::move(m), false);
}

void Shell::on_allowance_saved(core::Allowance a) {
    const std::string file = paths::allowance_file();
    std::error_code ec;
    std::filesystem::create_directories(Glib::path_get_dirname(file), ec);

    auto lg = log::get(log::Area::App);
    if (!core::allowance_save(file, a)) {
        if (lg) lg->error("allowance save failed");
        // Off for this run, whatever was asked for. If it was a grant, it is
        // not on record; if it was a withdrawal, it has to hold regardless.
        m_allowance = core::Allowance{};
        m_allowance_status.set_text(
            "That could not be saved, so delr does nothing on its own for now. "
            "What it was allowed before may return when delr restarts. See the log.");
        return;
    }
    if (lg) lg->info("allowance saved: reach={} standing={}",
                     core::reach_name(a.reach), a.standing);
    on_reload_allowance();
}

void Shell::on_reload_allowance() {
    std::string err;
    m_allowance = core::allowance_load(paths::allowance_file(), &err);
    if (auto lg = log::get(log::Area::App)) {
        if (!err.empty()) lg->error("allowance parse failed, nothing allowed: {}", err);
        else              lg->info("allowance loaded: reach={}",
                                   core::reach_name(m_allowance.reach));
    }
    paint_allowance_line();
}

void Shell::paint_allowance_line() {
    const std::int64_t now_s = Glib::DateTime::create_now_utc().to_unix();
    std::string line = allowance_text(m_allowance, now_s);
    if (core::allowance_in_force(m_allowance, now_s)) {
        if (!m_egress_ok)
            line += "  Nothing will run until the tunnel is set up.";
        if (core::allowance_may(m_allowance, core::Act::SendFollowUp, now_s) &&
            !core::mail_settings_validate(m_mail).empty())
            line += "  No mailbox is set up, so no follow-ups will go.";
        const int yours = core::allowance_left_for_you(
            m_caseload, m_rules, !core::profile_is_empty(m_profile), today());
        if (yours > 0)
            line += "  " + std::to_string(yours) +
                    " due listing(s) are left for you, because delr cannot read "
                    "those pages yet.";
    }
    // Only on a change: this runs on a timer, and setting the text again would
    // drop a selection somebody is halfway through copying.
    if (m_allowance_status.get_text().raw() != line) m_allowance_status.set_text(line);
}

// The panel follows the page. The mapping is a switch on the stack's own page
// name and not a member kept in step by hand, because a second copy of "which
// page are we on" is a second thing that can be wrong -- and the one that goes
// wrong is always the one nobody reads.
void Shell::on_page_changed() {
    const Glib::ustring page = m_stack.get_visible_child_name();
    if      (page == "cases")   m_panel.show_topic(core::Topic::Cases);
    else if (page == "trend")   { paint_trend(); m_panel.show_topic(core::Topic::Trend); }
    else if (page == "profile") m_panel.show_topic(core::Topic::You);
    else                        m_panel.show_topic(core::Topic::Roster);

    if (auto lg = log::get(log::Area::Shell))
        lg->debug("panel follows page {}", std::string(page));
}

// The whole shape, on demand. s20 asked for a flow chart of the process and
// this is the first half of the answer -- the six stages in words, from the
// same table the drawing will read. The drawing is s21's; shipping the words
// first means the stages can be argued with before they are in Cairo, which is
// the cheap order to be wrong in.
void Shell::on_show_shape() {
    // Not a peek: a user who asked for the shape wants it to stay while they
    // read it, and a peek would vanish the moment the pointer moved off the
    // button that produced it.
    m_panel.show_topic(core::Topic::Lifecycle);
    if (auto lg = log::get(log::Area::Shell)) lg->info("panel showing the lifecycle");
}

// Built on first open and kept. The window holds no state about anybody, so
// unlike every other surface here there is nothing to clear on hide -- see
// AboutWindow.hpp.
void Shell::on_about() {
    if (!m_about) m_about = std::make_unique<AboutWindow>(*this);
    m_about->present();
}

void Shell::on_dump_registry() { registry::dump(); }

}  // namespace delr
