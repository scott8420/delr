#pragma once
#include "AddCaseDialog.hpp"
#include "AllowanceDialog.hpp"
#include "ComposeDialog.hpp"
#include "MailDialog.hpp"
#include "PasteDialog.hpp"
#include "ReplyDialog.hpp"
#include "TeachDialog.hpp"
#include "EgressDialog.hpp"
#include "Panel.hpp"
#include "StateLock.hpp"

namespace delr { class AboutWindow; }
#include "widgets/Widgets.hpp"
#include "core/Allowance.hpp"
#include "core/Broker.hpp"
#include "core/Case.hpp"
#include "core/Chase.hpp"
#include "core/Egress.hpp"
#include "core/Guide.hpp"
#include "core/Intake.hpp"
#include "core/Journal.hpp"
#include "core/Landing.hpp"
#include "core/PageRules.hpp"
#include "core/Profile.hpp"
#include "net/Fetch.hpp"
#include "net/Mail.hpp"

#include <gtkmm/applicationwindow.h>
#include <giomm/menu.h>
#include <giomm/simpleaction.h>
#include <glibmm/dispatcher.h>

#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <thread>

// ─────────────────────────────────────────────────────────────────────────────
// Shell -- the app window, AND the split-class exemplar.
//
// Split across TUs by CATEGORY OF CODE, not by feature (CANON: vocabulary
// first, file layout second + the header is the index). The split costs ~nothing
// while the parts are small; retrofitting it after a class grows to thousands of
// lines is a multi-session migration, so the structure is installed on day one.
// Every method carries a trailing `// category:` tag naming the file its body
// lives in. Read the tag, open that file.
//
// Vocabulary
// ----------
//   Zones    -- construction of named regions: frame, header, sidebar+stack,
//               pages, menu model.            File: src/Shell_zones.cpp
//   Bindings -- what's wired to what: actions, accelerators.
//                                             File: src/Shell_bindings.cpp
//   Handlers -- slot bodies (on_*): what a user action actually does.
//                                             File: src/Shell_handlers.cpp
//   Work     -- what runs OFF the main thread, and what happens when it lands.
//               A category and not a feature: "the check" is one job today and
//               a scheduled run is the next, and both belong to the same
//               question -- which is who may touch a widget.
//                                             File: src/Shell_work.cpp
//   Glue     -- ctor + build_ui(): the ordered construct -> name/register ->
//               bind pass.                    File: src/Shell.cpp
//
// (Helpers arrives as src/Shell_helpers.cpp when the first shared sync routine
// does -- widen on demand, not for symmetry.)
// ─────────────────────────────────────────────────────────────────────────────
namespace delr {

class Shell : public Gtk::ApplicationWindow {
public:
    Shell();
    ~Shell() override;

    void build_ui();                          // category: glue

private:
    // ── zones ──────────────────────────────────────────────────────────────
    void build_shell();                       // category: zone: window + sidebar + stack
    void build_pages();                       // category: zone: roster + cases pages
    void build_profile_page();                // category: zone: the person
    void build_trend_page();                  // category: zone: exposure over time
    Glib::RefPtr<Gio::Menu> build_menu();     // category: zone: hamburger model

    // ── bindings ───────────────────────────────────────────────────────────
    void bind_actions();                      // category: bindings: actions

    // ── handlers ───────────────────────────────────────────────────────────
    void on_add_case();                       // category: handler: open the paste-a-URL dialog
    void on_case_committed(core::Case fresh);  // category: handler: commit + save + repaint
    void on_reload_roster();                  // category: handler: re-read the roster from disk
    void on_reload_cases();                   // category: handler: re-read the caseload from disk
    void paint_trend();                       // category: handler: re-derive and repaint
    void on_reload_rules();                   // category: handler: re-read the page rules from disk, shipped + authored
    void on_reload_statutes();                // category: handler: re-read the law table from disk
    void on_reload_egress();                  // category: handler: re-read the tunnel policy
    void on_reload_profile();                 // category: handler: re-read the profile and repaint the form
    void on_save_profile();                   // category: handler: read the form, validate, write 0600
    void on_case_selected();                  // category: handler: a row was picked
    void on_egress_settings();                // category: handler: open the tunnel settings
    void on_egress_saved(core::EgressPolicy p);  // category: handler: persist + repaint
    void on_mail_settings();                  // category: handler: the mailbox delr sends from
    void on_mail_saved(core::MailSettings s); // category: handler: persist it
    void on_reload_mail();                    // category: handler: re-read it from disk
    void on_mail_test();                      // category: handler: one message to ourselves
    void on_send_request(std::string case_id, core::OutMail m);  // category: handler: the user pressed Send
    void on_allowance_settings();             // category: handler: what delr may do on its own
    void on_allowance_saved(core::Allowance a);  // category: handler: persist + repaint
    void on_reload_allowance();               // category: handler: re-read the grant from disk
    void paint_allowance_line();              // category: handler: what is in force right now
    void on_dump_registry();
    // The panel follows the page. One place decides which leaf is resting, and
    // it is driven by the stack rather than set at each of the four call sites
    // that could change pages -- a page that opened with the previous page's
    // explanation would be worse than no explanation.
    void on_page_changed();                   // category: handler: panel follows the stack
    void on_show_shape();                     // category: handler: the lifecycle chart
    void on_about();                          // category: handler: what this is, and whose work is in it
    // Closing the one window ends the application. It also JOINS a check that
    // is still in flight (see ~Shell), so quitting mid-fetch waits for the
    // request to finish rather than tearing down memory the worker is writing
    // into. That wait is bounded by the fetch timeout and is not a hang.
    void on_quit();                  // category: handler: print the live widget tree

    // ── work ───────────────────────────────────────────────────────────────
    // One case, checked from a button. The threading is the shape EgressDialog
    // built for its preflight -- a single job slot, the button insensitive
    // while it is occupied, the worker handed copies and touching no widget --
    // and it is copied rather than reinvented, as that header asked.
    // Filing. Not work -- nothing leaves this machine on this path, which is
    // the whole point of it, so it lives with the handlers and not with the
    // thread.
    void on_teach();                          // category: handler: open the teaching window
    void on_rule_taught(core::PageRule p);    // category: handler: keep an authored rule
    void refresh_teach_button();
    void on_paste();                          // category: handler: open the pasted-page window
    void on_page_pasted(std::string case_id, core::PageVerdict v);  // category: handler: record what a pasted page said
    void refresh_paste_button();
    // Everything that follows a look, fetched or pasted: promote or relist the
    // case at `at`, and journal it. Appends to `news`; clears `kept` if a
    // history line could not be written. The caller saves.
    void settle_case(std::size_t at, core::Status was, int recheck,
                     std::string& news, bool& kept);
    void report_landing(const core::Landing& landed, const std::string& case_id,
                        std::string& news);   // category: work: the words for it
    void on_compose();                        // category: handler: open the request window
    void on_request_filed(std::string case_id, core::Method channel);  // category: handler: the user says they sent it
    void on_reply();                          // category: handler: open the record-a-reply window
    // The other end of the letter. Same seam as filing and the same standing:
    // delr cannot read the user's mail, so what lands in the journal is a
    // dated claim by a person, never an observation.
    void on_reply_recorded(std::string case_id, core::Answer a, core::Refusal r);
    void refresh_reply_button();
    // The follow-up queue, repainted. Derived on every reload from the
    // caseload, the journal, the statute and the date -- `core/Chase` stores
    // nothing, because overdue is a fact about a day and not about a case.
    void paint_chase_line(const std::string& now);

    void on_check_now();                      // category: work: start a check
    void on_check_done();                     // category: work: apply what came back
    // `unattended` when delr started it under an allowance; it goes into the
    // history and changes nothing about how the check runs.
    void start_check(const core::Case& k, bool unattended = false);  // category: work: fill the slot and go
    // The timer's turn: start at most one due check, if allowed. Always true,
    // so the timer keeps going across grants.
    // Hand one message to the mail provider. A null case is the mailbox test.
    // The attempt is in the history before the connection opens, and if it
    // cannot be written nothing is sent.
    void start_mail(const core::Case* k, core::MailKind kind, core::OutMail m,
                    bool unattended);         // category: work: one message
    void on_mail_done();                      // category: work: how it ended
    bool on_unattended_tick();                // category: work: one recheck, if allowed
    bool checking() const { return m_checking; }
    // Enables the button. Selection + a policy the validator does not complain
    // about; the judgment is `egress_policy_validate`'s, not this file's.
    //
    // It gates the ACTION and not the widget, and that is not a style choice:
    // a GTK4 button with an action name has its sensitivity driven BY the
    // action, so a `set_sensitive()` here would be silently overwritten the
    // next time the action reported its state. One owner of "can this be
    // pressed", same rule as everywhere else in this codebase.
    void refresh_check_button();              // category: work: the one gate
    // Its sibling, and gated differently ON PURPOSE: composing needs a
    // selected case and nothing else. It opens no socket and needs no tunnel,
    // and greying it out because the VPN is unconfigured would be the app
    // refusing to draft a letter over a network setting the letter never uses.
    void refresh_compose_button();

    // The check we decline to make. No thread and no socket: a funnel-only
    // broker has no listing page, so fetching costs the user a recorded visit
    // from their exit and returns nothing. Records the case and the journal
    // line on the main thread and comes straight back.
    void decline_check(const core::Case& k, core::Reason r);

    // Where the JSON lives. UI-side path resolution -- the core takes a plain
    // string and stays free of GTK (the seam).
    std::string roster_file() const;
    std::string cases_file() const;
    // What a fetched page has to say for a listing to count as gone. Ships
    // beside the roster and rots on its own schedule -- its own file, its own
    // env override, for the same reason it is its own table.
    std::string rules_file() const;
    // Rules the user TAUGHT. Read alongside the shipped file, never instead of
    // it; written by the teaching window and nothing else. Under state because
    // that is the writable place that is not the source tree -- see
    // `paths::rules_local_file` for why it is neither an asset nor state.
    std::string rules_local_file() const;
    // The tunnel policy. Mode 0600 on disk, because it holds this machine's
    // own address -- see core/Egress's pump.
    std::string egress_file() const;
    // The person. Mode 0600, under state, never in the tree -- see its pump.
    std::string profile_file() const;
    // The run history. The only state file that GROWS -- appended to, never
    // rewritten -- which is why its loss is the one that cannot be undone.
    std::string journal_file() const;

    // Write one entry, and NEVER fail the user's action over it.
    //
    // The caseload is authoritative about the present and the journal is
    // authoritative about the past, so a journal that will not write is a lost
    // record and not a lost result -- the check still happened and still
    // saved. Blocking the save on it would trade the thing the user asked for
    // against the record of having done it, which is the wrong way round.
    //
    // But it is not silent either. A privacy tool whose whole pitch is that it
    // keeps the history nobody else keeps does not get to drop history
    // quietly: false here puts a sentence on screen as well as in the log.
    bool record_entry(core::Entry& e);

    // Today, as ISO "YYYY-MM-DD". Also UI-side, and for the same reason: the
    // core does date ARITHMETIC but never asks what day it is. A pure function
    // that reads the clock isn't pure, and "what's due" would stop being
    // testable the moment the core could answer it itself.
    std::string today() const;

    // One row's worth of display text for a case. Deliberately a helper rather
    // than inline in the handler: the roster page will want the same treatment
    // when it grows columns, and this is the shape that gets shared.
    std::string case_row_text(const core::Case& k) const;

    // Titlebar.
    widgets::Button       m_add_button;
    widgets::MenuButton   m_menu_button;
    // The panel's switch. In the titlebar rather than the menu because it is
    // the control a lost user reaches for, and a lost user does not open menus.
    widgets::ToggleButton m_panel_toggle;

    // The paste-a-URL surface. A MEMBER, built once and hidden on close rather
    // than constructed per use (the Cairn lifetime pattern) -- see its header
    // for why hiding also clears.
    AddCaseDialog m_add_dialog;

    // The tunnel settings. A member for the same reason, and it also holds
    // `naked_exit` while open -- so it clears on hide, like the one above.
    EgressDialog m_egress_dialog;

    // What delr may do on its own. A member like the rest.
    AllowanceDialog m_allowance_dialog;
    MailDialog      m_mail_dialog;

    // The request window. A member for the same reason as the two above, and
    // the one with the strongest claim on "hiding clears" -- see its header.
    ComposeDialog m_compose_dialog;

    // The reply window. A member like the other four, and the smallest -- it
    // holds a case id, a broker name and a statute row, and clears on hide
    // anyway, because the exception is what people copy.
    ReplyDialog m_reply_dialog;

    // The teaching window. A member like the other three, and the one whose
    // "hiding clears" matters most -- it holds two broker pages about the user
    // while it is open. See its header.
    TeachDialog m_teach_dialog;

    // The pasted-page window. A member like the others, and it clears on hide
    // for the teaching window's reason: it holds a page about the user.
    PasteDialog m_paste_dialog;

    // Body: sidebar | ( stack | panel ).
    //
    // s20. The window ran as one column per page and Scott's report was that
    // it "runs vertically and blurs together" -- five sessions of correct
    // explanatory paragraphs, each added to the top of a page, until no page
    // had a shape. The split is the fix and the rule it enforces is simple:
    //
    //   CENTRE holds what is true about YOU -- the rows, the fields, the
    //          buttons, and the derived lines that report on your caseload.
    //   RIGHT  holds what is true about the PROGRAM -- the same words for
    //          every user on every day.
    //
    // The line is enforced by `core::guide_for`'s signature rather than by
    // care: it takes a Topic and nothing else, so there is no route by which a
    // case, a profile or a journal entry could reach the panel.
    widgets::Box          m_body;
    widgets::StackSidebar m_sidebar;
    widgets::Paned        m_split;
    widgets::Stack        m_stack;
    Panel                 m_panel;

    // Roster page: what the app IS, then the table it reads.
    //
    // The explainer is on THIS page rather than on Cases, and that is Scott's
    // call from s12. The roster answers "who are these companies"; the
    // question standing behind it is "and what is this program", and the two
    // belong together. It is also the page the app opens on, so it is the
    // first thing anyone reads.
    widgets::Box            m_roster_page;
    widgets::Label          m_roster_lede;
    widgets::Label          m_roster_how;
    widgets::Reported       m_roster_status;
    widgets::Separator      m_roster_rule;
    widgets::ScrolledWindow m_roster_scroll;
    widgets::ListBox        m_roster_list;

    // Cases page: a status line, an exposure roll-up, and the scrolling list.
    widgets::Box            m_cases_page;
    // The tunnel's state, above everything else on this page. s8 puts the
    // check button here, and a page offering to check with no tunnel
    // configured would be offering something that cannot happen.
    widgets::Reported       m_egress_status;
    // What delr may do unprompted, always on show: a program acting by itself
    // should not need a menu opened to find that out.
    widgets::Reported       m_allowance_status;
    widgets::Reported       m_cases_status;
    widgets::Label          m_cases_exposure;
    // The maintenance queue: listings we fetched and could not READ. Its own
    // line rather than a footnote in the status, because it is the honest
    // denominator for every "N listings verified" this app will ever say.
    widgets::Label          m_cases_maintenance;
    // The follow-up queue: requests that want a PERSON. Its own line, below the
    // maintenance one and above the buttons, because the two lines are the same
    // shape of sentence about two different failures -- one is a rule we cannot
    // read with, the other is a company that has not answered. Neither is a
    // verdict about a listing and both are things somebody has to do.
    widgets::Label          m_cases_chase;
    // Check a case, and what the last one said. The button acts on the
    // SELECTED row: one case checked deliberately, not a run.
    widgets::Box            m_check_row;
    widgets::Button         m_check_button;
    // The third. It is on this row rather than in a menu because the moment a
    // user needs it is the moment a check comes back saying the page could not
    // be read -- and that sentence is printed two lines below this button.
    widgets::Button         m_teach_button;
    // The way to check a site that refuses delr's fetch. Needs a rule, so it
    // sits after the button that makes one.
    widgets::Button         m_paste_button;
    // Its neighbour, and the second thing a user can do to a selected case.
    // Beside the check rather than in the menu because the two are one
    // errand: look at the listing, then ask them to take it down.
    widgets::Button         m_compose_button;
    // The fourth, and the only one on this row that is about the CORRESPONDENCE
    // rather than about the page. It sits here because filing and chasing are
    // one errand seen from two ends, and a user who has just pressed "Compose
    // request" is exactly the user who will be back in three weeks with a
    // reply in their inbox.
    widgets::Button         m_reply_button;
    widgets::Reported       m_check_state;
    widgets::ScrolledWindow m_cases_scroll;
    widgets::ListBox        m_cases_list;

    // Trend page: is the pile shrinking. Derived on every paint, never stored.
    widgets::Box            m_trend_page;
    widgets::ScrolledWindow m_trend_scroll;
    widgets::Box            m_trend_body;
    widgets::Reported       m_trend_headline;
    widgets::Reported       m_trend_details;
    widgets::Grid           m_trend_months;
    widgets::ListBox        m_trend_list;

    // ── Profile page: the person ────────────────────────────────────────────
    // A caption, a scrolling multi-line box, one term per line. Grouped into a
    // struct rather than fifteen loose members, because five fields that
    // behave identically should be BUILT identically -- and because the next
    // field this form grows should cost one line here, not three.
    //
    // The parse and the join are `core::terms_parse` / `terms_join`. This
    // struct holds no opinion about what a term is: the surface decides
    // nothing, and "one per line" is the only thing it knows.
    struct TermBox {
        widgets::Label          caption;
        widgets::ScrolledWindow scroll;
        widgets::TextView       view;
        explicit TermBox(const std::string& id)
            : caption(id + ".caption"), scroll(id + ".scroll"), view(id + ".view") {}
        void build(const std::string& label, const std::string& hint);
        std::string text() const;
        void set_text(const std::string& s);
    };

    widgets::Box            m_profile_page;
    widgets::Label          m_profile_lede;
    // Scott, on the tunnel at s13: "I don't know how it really helps but I
    // just thought it wise." He is right and the app never told him why, which
    // means it has been asking for trust it did not earn. This label is the
    // answer, and it is on THIS page because this is the page where a person
    // types the things a check will carry to a broker.
    widgets::Label          m_profile_tunnel;
    widgets::Separator      m_profile_rule;
    widgets::ScrolledWindow m_profile_scroll;
    widgets::Box            m_profile_form;

    widgets::Label          m_profile_name_caption;
    widgets::Entry          m_profile_name;
    TermBox                 m_profile_aka;
    TermBox                 m_profile_emails;
    widgets::Label          m_profile_contact_caption;
    widgets::Entry          m_profile_contact;
    TermBox                 m_profile_phones;
    TermBox                 m_profile_usernames;
    TermBox                 m_profile_places;
    widgets::Label          m_profile_year_caption;
    widgets::Entry          m_profile_year;
    // The one field on this form that is not a search term. Every other box
    // answers "is this page about me"; this one answers "may I demand this, or
    // am I asking a favour" -- see `Profile::residency`.
    widgets::Label          m_profile_residency_caption;
    widgets::Entry          m_profile_residency;

    widgets::Box            m_profile_actions;
    widgets::Button         m_profile_save;
    // What is in the profile and what it is worth, plus anything the validator
    // objected to. One line the user can read; never a value from the form.
    widgets::Reported       m_profile_status;

    // Core state (model side of the one real seam).
    core::Roster    m_roster;
    core::Caseload  m_caseload;
    // False when the last load failed to parse. The caseload is empty then too,
    // and the trend page must not report that as nothing being listed.
    bool            m_caseload_readable = true;
    // The MERGED table -- what shipped, overlaid with what the user taught.
    // Everything that reads a rule reads this one, so a taught rule is live
    // the moment it is saved and nothing downstream has to know there were two
    // files.
    core::PageRules m_rules;
    // The authored half on its own, because it is the half that gets written
    // back. Merging is one-way: saving the merged table would copy every
    // shipped rule into the user's file and freeze it there.
    core::PageRules m_rules_local;
    // The third asset. Loaded once at startup with the other two; the row that
    // applies to this user is chosen by `Profile::residency` at compose time,
    // not held as a member -- the profile can be edited while the app is up.
    core::Statutes  m_statutes;
    // Loaded at startup, edited through the form, saved by the Shell -- the
    // same shape as the egress policy. It is the app's answer to "is this
    // listing mine", and until s14 that answer was always "cannot tell".
    core::Profile   m_profile;

    // ── the job slot ───────────────────────────────────────────────────────
    // Written on the main thread before the worker starts, read by the worker,
    // written by the worker, read on the main thread after `m_check_done`
    // fires. Nothing else crosses, and only one job exists at a time.
    //
    // The PAGE ITSELF never appears here. `page_check` runs on the worker, so
    // the broker's body -- the single most sensitive string this program ever
    // holds -- lives in one stack frame and dies with it. What crosses the
    // thread boundary is a verdict.
    bool                    m_checking = false;
    bool                    m_job_unattended = false;
    std::thread             m_check_worker;
    Glib::Dispatcher        m_check_done;

    std::string             m_job_case_id;    // the case to write back to
    std::string             m_job_url;        // PII: the listing. Cleared on landing.
    core::EgressPolicy      m_job_policy;
    core::PageRule          m_job_rule;
    bool                    m_job_has_rule = false;
    core::Verdict           m_job_verdict = core::Verdict::Unconfigured;
    net::FetchError         m_job_error = net::FetchError::NotBuilt;
    bool                    m_job_ours  = true;   // pessimistic: nothing judged yet
    // PII, like `m_job_url`, and cleared on landing for the same reason: these
    // are the user's own identifiers, derived from the profile at the moment
    // the job starts and thrown away with the fetch. They are never persisted
    // with a case and never logged.
    core::PageNeedles       m_job_needles;
    core::PageVerdict       m_job_page  = core::PageVerdict::NoResponse;
    long                    m_job_ms    = 0;

    // ── the mail slot ──────────────────────────────────────────────────────
    // The check slot's rules: filled here, worked on by one thread, read back
    // after `m_mail_done`. Its own slot, so a slow page does not hold up a
    // message the user pressed Send on.
    bool                    m_mailing = false;
    bool                    m_mail_unattended = false;
    core::MailKind          m_mail_kind = core::MailKind::None;
    core::Case              m_mail_case;      // a copy; PII, cleared on landing
    core::OutMail           m_mail_out;       // likewise
    core::MailSettings      m_mail_with;
    core::EgressPolicy      m_mail_policy;
    net::MailResult         m_mail_result;
    std::thread             m_mail_worker;
    Glib::Dispatcher        m_mail_done;

    core::MailSettings      m_mail;

    // True when the saved policy validates clean. Asked of the validator at
    // load time and cached for the button; never re-derived here.
    bool m_egress_ok = false;

    // Held because the check button's sensitivity lives here -- see above.
    Glib::RefPtr<Gio::SimpleAction> m_check_action;
    Glib::RefPtr<Gio::SimpleAction> m_compose_action;
    Glib::RefPtr<Gio::SimpleAction> m_teach_action;
    Glib::RefPtr<Gio::SimpleAction> m_paste_action;
    Glib::RefPtr<Gio::SimpleAction> m_reply_action;

    // The About window. NOT a plain member like the other five, and the
    // difference is deliberate: it is opened rarely, it is the only window here
    // that holds nothing about the person, and it costs a resource lookup and
    // eight notice rows to build. Lazy, held by pointer, hide-on-close.
    //
    // Forward-declared, so `~Shell()` must be defined out-of-line in a TU that
    // includes AboutWindow.hpp -- otherwise the unique_ptr deleter is
    // instantiated against an incomplete type. Shell.cpp carries that include.
    std::unique_ptr<AboutWindow> m_about;

    // Loaded at startup, edited through the dialog, saved by the Shell. A
    // default-constructed policy refuses everything, so a first run with no
    // file on disk is a program that will not fetch -- which is correct.
    core::EgressPolicy m_egress;

    // Ours to write for as long as the window is open, so a timed
    // `--run-due` stands down instead of having its work overwritten.
    StateLock m_state_lock;

    core::Allowance       m_allowance;
    // Rechecked unprompted today, so nothing is fetched twice in a day.
    std::set<std::string> m_unattended_tried;
    std::string           m_unattended_day;
    // Not before this (monotonic seconds). Set when our own tunnel refuses:
    // each refusal moves a listing to tomorrow, and carrying on would do that
    // to all of them over one dropped connection.
    std::int64_t          m_unattended_not_before = 0;
};

}  // namespace delr
