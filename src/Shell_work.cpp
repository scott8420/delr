// Work -- what runs off the main thread, and what happens when it lands.
//
// ─────────────────────────────────────────────────────────────────────────────
// THE CHECK. Every piece of this has existed for sessions and none of them were
// wired to anything a person could press: `core/Egress` decides whether a
// request may leave, `net/Observer` produces the evidence for that decision,
// `net/Fetch` carries the request, `core/PageRules` reads the page, and
// `core/Case` records what was seen. This file is the button, and it is
// deliberately nothing else -- every judgment below belongs to one of those
// modules and is ASKED rather than repeated here.
//
// The order, and why it is that order:
//
//   1. preflight        -- gather fresh evidence about the tunnel
//   2. fetch            -- which runs `egress_check` ITSELF and refuses with a
//                          verdict. The gate is not something this file
//                          remembers to do; it is the function it calls.
//   3. page_check       -- what the page says, if there was one to read
//   4. apply            -- `apply_egress_refusal` or `apply_page_verdict`
//   5. promotion        -- believing it gone, or noticing it came back
//
// ── One case, not a run ──────────────────────────────────────────────────────
// The button acts on the SELECTED row. Fifty listings, rate-limited, resumable
// and cancellable is a different piece of work with a different shape (s10-11),
// and pretending this is that would be building the queue by accident.
//
// ── The page never crosses the thread boundary ───────────────────────────────
// `page_check` runs ON THE WORKER, so the broker's page about the user -- the
// most sensitive string this program ever holds -- lives in one stack frame and
// dies with it. What comes back to the main thread is a verdict. The listing
// url is cleared the moment the job lands, for the same reason.
//
// ── A fresh preflight every time ─────────────────────────────────────────────
// The policy has a preflight TTL and `egress_check` judges staleness against
// it, so a cached observation would be legitimate -- and deciding HERE whether
// the cached one is still good would be a second staleness rule, in the file
// least equipped to own one. One case per press makes the cost two extra round
// trips, which nobody will notice. A run over fifty listings will, and that is
// the session that gets to reopen this.
//
// ── The needles, at last ─────────────────────────────────────────────────────
// This comment said "the profile, which is s9-s10" and then went on saying it
// through s13. It is s14 and the profile exists, so `PageNeedles` is now
// derived from it -- see `core::needles_for`, which is where the decisions
// about WHICH terms may confirm a page live.
//
// Derived at job start on the main thread and copied into the slot, not read
// from `m_profile` on the worker. The form can be edited and saved while a
// check is in flight, and a check should be judged against the profile it
// STARTED with rather than one that changed underneath it -- the same
// reasoning that copies the page rule rather than pointing at it.
//
// An EMPTY profile still yields `NoNeedles` -- Indeterminate, never NotFound,
// straight into the maintenance queue. That remains the honest state, and it
// is now a state the user can leave.
// ─────────────────────────────────────────────────────────────────────────────
#include "Shell.hpp"
#include "Keyring.hpp"
#include "Log.hpp"
#include "core/Chase.hpp"

#include "core/Landing.hpp"
#include "net/Check.hpp"

#include <glibmm/datetime.h>
#include <glibmm/miscutils.h>
#include <gtkmm/listboxrow.h>

#include <chrono>
#include <filesystem>

namespace delr {
namespace {

// The core has no clock, here as everywhere: `Case` takes `today`, the egress
// judgment takes `now_s`. This is the caller supplying it.
std::int64_t now_monotonic_s() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

}  // namespace

// ── The one gate on the button ───────────────────────────────────────────────
// Three conditions, none of them a judgment of this file's own: something is
// selected, the validator had no complaints about the policy, and the single
// job slot is free. A window that offered a check with no tunnel configured
// would be offering something that cannot happen.
void Shell::refresh_check_button() {
    const bool selected = m_cases_list.get_selected_row() != nullptr;
    if (m_check_action)
        m_check_action->set_enabled(selected && m_egress_ok && !checking());

    if (checking())
        m_check_button.set_tooltip_text("A check is already running.");
    else if (!m_egress_ok)
        m_check_button.set_tooltip_text(
            "The tunnel is not set up yet — see “Tunnel and privacy” in the "
            "menu. Checks go out through a tunnel or they do not go out.");
    else if (!selected)
        m_check_button.set_tooltip_text("Pick a case below first.");
    else
        m_check_button.set_tooltip_text(
            "Fetch the selected listing through the tunnel and record what the "
            "page says");
}

void Shell::on_check_now() {
    if (checking()) return;
    auto* row = m_cases_list.get_selected_row();
    if (!row) return;
    const int i = row->get_index();
    if (i < 0 || static_cast<std::size_t>(i) >= m_caseload.size()) return;
    start_check(m_caseload[static_cast<std::size_t>(i)]);
}

// ── The job slot ─────────────────────────────────────────────────────────────
// The shape EgressDialog built for its preflight, copied as that header asked:
// one slot, the button insensitive while it is occupied, the worker handed
// copies and touching no widget. If a third caller ever wants it, lift it out
// rather than writing it a third time.
// ── Declining, which is a result and not an absence ──────────────────────────
// No thread, no socket, no round trip. The case is recorded as indeterminate
// with a reason the same way a failed fetch would be -- fail closed applies to
// a fetch we chose not to make exactly as much as to one that came back a wall
// -- and the journal gets a `Declined` line saying nothing left this machine.
void Shell::decline_check(const core::Case& k, core::Reason r) {
    auto lg = log::get(log::Area::Cases);

    std::size_t at = m_caseload.size();
    for (std::size_t i = 0; i < m_caseload.size(); ++i)
        if (m_caseload[i].id == k.id) { at = i; break; }
    if (at == m_caseload.size()) return;

    // Tomorrow rather than in 45 days would be wrong here: unlike a tunnel
    // outage this is not going to resolve itself overnight. `NoListingPage` is
    // nobody's to fix, so the broker's own rhythm is the honest cadence.
    const auto* b = core::roster_find(m_roster, m_caseload[at].broker_id);
    const int recheck = b ? b->recheck_days : 45;
    const std::string who = b ? b->name : m_caseload[at].broker_id;

    m_caseload[at] = core::apply_check(m_caseload[at], core::Outcome::Indeterminate,
                                       r, today(), recheck);
    // Not the broker being difficult and not a rule that rotted -- there is no
    // page. A streak here would argue a live case toward Abandoned on the
    // strength of the broker's site design, which is the same mistake s15
    // stopped the attributed walls from making.
    m_caseload[at].consecutive_failures = 0;

    core::Entry declined = core::entry_declined(m_caseload[at], r, today());
    const bool kept = record_entry(declined);

    if (lg) lg->info("check: case:{} declined -> {}/{}", k.id,
                     core::outcome_name(m_caseload[at].outcome),
                     core::reason_name(m_caseload[at].reason));

    const std::string file = cases_file();
    std::error_code ec;
    std::filesystem::create_directories(Glib::path_get_dirname(file), ec);
    if (!core::caseload_save(file, m_caseload)) {
        if (lg) lg->error("check: save failed");
        m_check_state.set_text(who +
            ": nothing was sent, and the result could NOT be saved -- see the log.");
        refresh_check_button();
        return;
    }

    on_reload_cases();
    m_check_state.set_text(
        who + " publishes no stable listing page, only a lead-capture funnel. "
              "Nothing was sent -- checking one would cost you a visit from your "
              "exit address and tell us nothing." +
        std::string(kept ? "" :
            "  (The history could not be written -- see the log.)"));
}

// ── The timer's turn ─────────────────────────────────────────────────────────
// One listing per tick, through the same `start_check` the button uses, so the
// tunnel gate and the recording are the same code and not a second copy.
bool Shell::on_unattended_tick() {
    // First, and even when nothing will run: this is what makes the line change
    // when a grant runs out with the window open.
    paint_allowance_line();
    if (!m_egress_ok) return true;

    // A follow-up first: it is owed to a date, and a recheck can wait a turn.
    if (!m_mailing) {
        const core::Statute* law = core::statute_for(m_statutes, m_profile.residency);
        const core::Journal j = core::journal_load(journal_file());
        const core::Case* k = core::mail_next_follow_up(
            m_allowance, m_caseload, m_roster, j, m_mail, law, today(),
            Glib::DateTime::create_now_utc().to_unix());
        const core::Broker* b = k ? core::roster_find(m_roster, k->broker_id) : nullptr;
        if (b) {
            const core::Chase c = core::chase_for(*k, j, law, today());
            core::OutMail m = core::compose_follow_up(m_profile, m_mail, *b, *k, *law,
                                                      c.filed_on, c.due_on);
            if (m.route.ok()) {
                start_mail(k, core::MailKind::FollowUp, std::move(m), true);
                return true;
            }
        }
    }

    if (checking()) return true;
    if (now_monotonic_s() < m_unattended_not_before) return true;

    const std::string day = today();
    if (day != m_unattended_day) {
        m_unattended_day = day;
        m_unattended_tried.clear();
    }

    const std::int64_t now_s = Glib::DateTime::create_now_utc().to_unix();
    const core::Case* k = core::allowance_next_recheck(
        m_allowance, m_caseload, m_rules, !core::profile_is_empty(m_profile),
        m_unattended_tried, day, now_s);
    if (!k) return true;

    m_unattended_tried.insert(k->id);
    if (auto lg = log::get(log::Area::Cases))
        lg->info("check: case:{} unattended", k->id);
    start_check(*k, true);
    return true;
}

void Shell::start_check(const core::Case& k, bool unattended) {
    if (checking()) return;
    m_job_unattended = unattended;
    if (m_check_worker.joinable()) m_check_worker.join();   // the previous, finished

    m_job_case_id = k.id;
    m_job_url     = k.url;          // PII, and the reason this member is cleared below
    m_job_policy  = m_egress;
    // PII too, and cleared on landing alongside the url. The profile's own
    // terms, shaped for a substring matcher by core::needles_for.
    m_job_needles = core::needles_for(m_profile);

    // The rule is copied INTO the job rather than pointed at: `m_rules` can be
    // reloaded from the menu while a check is in flight, and a pointer into a
    // vector that has been reassigned is the kind of bug that only shows up on
    // the machine that is not mine.
    const core::PageRule* rule = core::rules_find(m_rules, k.broker_id);
    m_job_has_rule = (rule != nullptr);
    m_job_rule     = rule ? *rule : core::PageRule{};

    // ── The fetch we refuse to make ──────────────────────────────────────────
    // s15 built `rule_verifiable` and said the caller consults it BEFORE
    // fetching, and then the caller did not. A funnel-only broker publishes no
    // stable per-person page: fetching one hands them a recorded visit from
    // the user's exit address and returns nothing about the listing. The worst
    // trade in the program, and until this line the app was still making it.
    //
    // Recorded as `Declined` rather than a check that failed, because the
    // distinction the journal exists to keep is whether the broker was
    // contacted at all.
    if (!core::rule_verifiable(m_job_has_rule ? &m_job_rule : nullptr)) {
        m_job_url.clear();
        m_job_needles = core::PageNeedles{};
        decline_check(k, core::Reason::NoListingPage);
        return;
    }

    m_job_verdict = core::Verdict::Unconfigured;
    m_job_error   = net::FetchError::NotBuilt;
    m_job_ours    = true;                        // pessimistic until judged
    m_job_page    = core::PageVerdict::NoResponse;
    m_job_ms      = 0;

    m_checking = true;
    refresh_check_button();      // insensitive HERE, on the main thread
    m_check_state.set_text(
        std::string(unattended ? "Rechecking a due listing… " : "Checking… ") +
        "preflighting the tunnel first, then fetching the page.");

    m_check_worker = std::thread([this] {
        const std::int64_t now = now_monotonic_s();

        // The page is read and dropped in there; only a verdict comes back.
        const net::CheckResult r = net::run_check(
            m_job_url, m_job_policy, m_job_has_rule ? &m_job_rule : nullptr,
            m_job_needles, now);
        m_job_verdict = r.verdict;
        m_job_error   = r.error;
        m_job_ours    = r.ours;
        m_job_page    = r.page;
        m_job_ms      = r.ms;

        m_check_done.emit();
    });
}

// ── After a look ─────────────────────────────────────────────────────────────
// Shared by the fetch and the paste, so what a sighting or an absence leads to
// cannot depend on which of them produced it.
void Shell::settle_case(std::size_t at, core::Status was, int recheck,
                        std::string& news, bool& kept) {
    const std::string case_id = m_caseload[at].id;
    core::Landing landed =
        core::land_belief(m_caseload, case_id, was, today(), recheck);
    for (core::Entry& e : landed.entries)
        if (!record_entry(e)) kept = false;
    report_landing(landed, case_id, news);
}

// The words for it. What happened was decided in core/Landing.
void Shell::report_landing(const core::Landing& landed, const std::string& case_id,
                           std::string& news) {
    if (landed.promotion == core::Promotion::Removed) {
        const core::Case* k = core::caseload_find(m_caseload, case_id);
        news += k && k->provenance == core::Provenance::PagePasted
                    ? "  Believed removed — in part or in whole on pages you "
                      "pasted, and marked that way."
                    : "  Believed removed — on our own fetch of the live page, "
                      "not on anyone's claim.";
    } else if (!landed.successor_id.empty()) {
        news += "  It is back. The old case is closed as relisted and " +
                landed.successor_id + " has been opened in its place.";
        if (auto lg = log::get(log::Area::Cases))
            lg->warn("check: {} relisted, successor {}", case_id, landed.successor_id);
    }
}

// ── Mail ─────────────────────────────────────────────────────────────────────

void Shell::start_mail(const core::Case* k, core::MailKind kind, core::OutMail m,
                       bool unattended) {
    if (m_mailing) {
        const char* busy = "Another message is still being sent. Try again in a moment.";
        if (k) m_check_state.set_text(busy); else m_mail_dialog.show_result(busy);
        return;
    }
    if (m_mail_worker.joinable()) m_mail_worker.join();

    m_mail_case = k ? *k : core::Case{};
    if (k) {
        core::Entry e =
            core::entry_mailed(m_mail_case, kind, core::Delivery::Trying, today());
        e.unattended = unattended;
        if (!record_entry(e)) {
            m_check_state.set_text(
                "The history could not be written, so nothing was sent — see the log.");
            return;
        }
    }

    m_mail_kind       = kind;
    m_mail_out        = std::move(m);
    m_mail_with       = m_mail;
    m_mail_policy     = m_egress;
    m_mail_unattended = unattended;
    m_mail_result     = net::MailResult{};
    m_mailing         = true;
    if (k) m_check_state.set_text(kind == core::MailKind::FollowUp
                                      ? "Sending a follow-up…" : "Sending…");

    m_mail_worker = std::thread([this] {
        // Here and not on the main thread: the keyring may stop to ask for its
        // own password.
        const std::string pw = keyring::lookup(m_mail_with.login());
        m_mail_result = net::send_mail(m_mail_out, m_mail_with, pw, m_mail_policy,
                                       now_monotonic_s());
        m_mail_done.emit();
    });
}

void Shell::on_mail_done() {
    if (!m_mailing) return;   // already landed by the destructor
    if (m_mail_worker.joinable()) m_mail_worker.join();
    m_mailing  = false;
    m_mail_out = core::OutMail{};
    const core::Case k = std::move(m_mail_case);
    m_mail_case = core::Case{};

    std::string said = net::mail_error_text(m_mail_result.error);
    if (m_mail_result.error == net::MailError::Tunnel)
        said += std::string("  ") + core::verdict_text(m_mail_result.verdict);

    if (auto lg = log::get(log::Area::Cases))
        lg->info("mail: case:{} {} {} {}", k.id.empty() ? "-" : k.id,
                 core::mail_kind_name(m_mail_kind),
                 net::mail_error_name(m_mail_result.error),
                 core::delivery_name(m_mail_result.delivery));

    if (m_mail_kind == core::MailKind::None) {
        m_mail_dialog.show_result(
            m_mail_result.error == net::MailError::None
                ? "Sent as " + m_mail_with.address + ". Open it to check that "
                  "companies would see that address and no other."
                : said);
        return;
    }

    core::Entry e =
        core::entry_mailed(k, m_mail_kind, m_mail_result.delivery, today());
    e.unattended = m_mail_unattended;
    const bool kept = record_entry(e);

    // An accepted first request is a filing, the same as one the user sent:
    // that row is what the deadline is counted from.
    if (m_mail_kind == core::MailKind::Request &&
        m_mail_result.delivery == core::Delivery::Accepted)
        on_request_filed(k.id, core::Method::Email);

    const auto* b = core::roster_find(m_roster, k.broker_id);
    m_check_state.set_text(
        std::string(m_mail_kind == core::MailKind::FollowUp ? "Follow-up to " : "Request to ") +
        (b ? b->name : k.broker_id) + ": " + said +
        (kept ? "" : "  (The history could not be written — see the log.)"));
}

// ── What came back ───────────────────────────────────────────────────────────
void Shell::on_check_done() {
    m_checking = false;
    if (m_check_worker.joinable()) m_check_worker.join();
    m_job_url.clear();     // PII: held only as long as the fetch needed it
    m_job_needles = core::PageNeedles{};   // and the user's own terms with it

    auto lg = log::get(log::Area::Cases);

    // Find the case AGAIN, by id. The caseload may have moved underneath while
    // the worker was out -- a reload from the menu, a case added -- and writing
    // back to a remembered index would write the result onto somebody else's
    // listing. Same reasoning as re-minting an id at commit time.
    std::size_t at = m_caseload.size();
    for (std::size_t i = 0; i < m_caseload.size(); ++i)
        if (m_caseload[i].id == m_job_case_id) { at = i; break; }

    if (at == m_caseload.size()) {
        if (lg) lg->warn("check: case {} is gone; nothing recorded", m_job_case_id);
        m_check_state.set_text(
            "That case is no longer in the caseload, so nothing was recorded.");
        refresh_check_button();
        return;
    }

    const auto* b = core::roster_find(m_roster, m_caseload[at].broker_id);
    const std::string who = b ? b->name : m_caseload[at].broker_id;
    // The broker's own rhythm for how often a removal is worth re-verifying.
    // A missing broker is a caseload validation problem, already logged; 45 is
    // the schema's own default rather than a number invented here.
    const int recheck = b ? b->recheck_days : 45;

    const std::string said =
        !m_job_ours ? core::page_verdict_text(m_job_page)
        : m_job_error == net::FetchError::Refused ? core::verdict_text(m_job_verdict)
                                                  : net::fetch_error_text(m_job_error);

    // What was seen, what is now believed, and the lines for the history all
    // come from the core. `--run-due` lands its checks through the same call.
    core::Landing landed = core::land_check(m_caseload, m_job_case_id, m_job_ours,
                                            m_job_page, today(), recheck,
                                            m_job_unattended);
    bool kept = true;
    for (core::Entry& e : landed.entries)
        if (!record_entry(e)) kept = false;

    // An hour. See the member.
    if (m_job_ours && m_job_unattended)
        m_unattended_not_before = now_monotonic_s() + 3600;

    std::string news;
    report_landing(landed, m_job_case_id, news);

    // The log gets an id, a named verdict and an outcome. No url, no page, no
    // address -- `egress_log_ref` and the *_name functions are the only things
    // in this program that may describe a check in a file.
    if (lg)
        lg->info("check: case:{} {} {} -> {}/{}", m_job_case_id,
                 core::egress_log_ref(m_job_policy, m_job_verdict),
                 m_job_ours ? net::fetch_error_name(m_job_error)
                            : core::page_verdict_name(m_job_page),
                 core::outcome_name(m_caseload[at].outcome),
                 core::reason_name(m_caseload[at].reason));

    const std::string file = cases_file();
    std::error_code ec;
    std::filesystem::create_directories(Glib::path_get_dirname(file), ec);

    if (!core::caseload_save(file, m_caseload)) {
        // The result is in memory and not on disk. Say so plainly: silently
        // losing a check is worse than not having run one, because the next
        // run will believe it is the first.
        if (lg) lg->error("check: save failed");
        m_check_state.set_text(who + ": " + said +
                               "  This result could NOT be saved — see the log.");
        refresh_check_button();
        return;
    }

    // Repaint FROM DISK, as the intake path does: the reload proves the write
    // round-tripped, so the row and the file agree by construction rather than
    // by assumption. It also restores the selection, so the same case can be
    // checked again without hunting for it.
    on_reload_cases();
    // ── The sentence only a history can produce ──────────────────────────────
    // `Case` knows this listing is walled and knows how many failures have
    // stacked up. It cannot say SINCE WHEN, because it holds one check and
    // this is the second, or the ninth. The journal can, and the difference is
    // between a user shrugging at a red row and a user knowing that Spokeo has
    // refused this machine since March -- or, when the wall is `ClientBlocked`,
    // knowing it is ours to fix and not worth them touching at all.
    std::string history;
    if (m_caseload[at].outcome == core::Outcome::Indeterminate &&
        core::reason_is_wall(m_caseload[at].reason)) {
        const core::Journal j = core::journal_load(journal_file());
        const std::string since = core::journal_walled_since(j, m_job_case_id);
        // Only from the second wall on. "Refusing us since today" is a
        // sentence with no information in it, and printing it would teach the
        // user to skip the line that will matter on the ninth check.
        const int days = core::date_days_between(since, today());
        if (!since.empty() && days > 0) {
            history = "  This wall has been up for " + std::to_string(days) +
                      " day" + (days == 1 ? "" : "s") + ", since " + since + ".";
            if (m_caseload[at].reason == core::Reason::ClientBlocked)
                history += "  That is ours to fix, not yours — changing exits "
                           "will not help. You can still open the listing in "
                           "your browser and use “Check a pasted page”.";
            else if (m_caseload[at].reason == core::Reason::EgressBlocked)
                history += "  A different exit, or a different city, is the "
                           "thing to try.";
        }
    }

    // The result saved; only the record of it did not. Said out loud rather
    // than swallowed: an app whose entire pitch is that it keeps the history
    // nobody else keeps does not get to lose a line quietly.
    m_check_state.set_text(std::string(m_job_unattended ? "Rechecked by delr. " : "") +
        who + ": " + said + news + history +
        (kept ? "" : "  (The history could not be written — see the log.)"));
}

}  // namespace delr
