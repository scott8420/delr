// Shell -- glue only: the ctor and the ordered build_ui() pass.
// Everything else lives in Shell_{zones,bindings,handlers}.cpp; the header is
// the index (CANON).
#include "Shell.hpp"
#include "AboutWindow.hpp"
#include "Log.hpp"
#include "Paths.hpp"

#include <chrono>
#include <thread>

namespace delr {

Shell::Shell()
    : m_add_button("shell.add", "Add case"),
      m_menu_button("shell.menu"),
      m_panel_toggle("shell.panel.toggle"),
      m_body("shell.body", Gtk::Orientation::HORIZONTAL),
      m_sidebar("shell.sidebar"),
      m_split("shell.split", Gtk::Orientation::HORIZONTAL),
      m_stack("shell.pages"),
      m_roster_page("shell.roster", Gtk::Orientation::VERTICAL),
      m_roster_lede("shell.roster.lede"),
      m_roster_how("shell.roster.how"),
      m_roster_status("shell.roster.status"),
      m_roster_rule("shell.roster.rule"),
      m_roster_scroll("shell.roster.scroll"),
      m_roster_list("shell.roster.list"),
      m_cases_page("shell.cases", Gtk::Orientation::VERTICAL),
      m_egress_status("shell.cases.egress"),
      m_allowance_status("shell.cases.allowance"),
      m_cases_status("shell.cases.status"),
      m_cases_exposure("shell.cases.exposure"),
      m_cases_maintenance("shell.cases.maintenance"),
      m_cases_chase("shell.cases.chase"),
      m_check_row("shell.cases.check", Gtk::Orientation::HORIZONTAL, 8),
      m_check_button("shell.cases.check.button"),
      m_teach_button("shell.cases.teach.button"),
      m_paste_button("shell.cases.paste.button"),
      m_compose_button("shell.cases.compose.button"),
      m_reply_button("shell.cases.reply.button"),
      m_check_state("shell.cases.check.state"),
      m_cases_scroll("shell.cases.scroll"),
      m_cases_list("shell.cases.list"),
      m_trend_page("shell.trend", Gtk::Orientation::VERTICAL),
      m_trend_scroll("shell.trend.scroll"),
      m_trend_body("shell.trend.body", Gtk::Orientation::VERTICAL),
      m_trend_headline("shell.trend.headline"),
      m_trend_details("shell.trend.details"),
      m_trend_months("shell.trend.months"),
      m_trend_list("shell.trend.list"),
      m_profile_page("shell.profile", Gtk::Orientation::VERTICAL),
      m_profile_lede("shell.profile.lede"),
      m_profile_tunnel("shell.profile.tunnel"),
      m_profile_rule("shell.profile.rule"),
      m_profile_scroll("shell.profile.scroll"),
      m_profile_form("shell.profile.form", Gtk::Orientation::VERTICAL, 4),
      m_profile_name_caption("shell.profile.name.caption"),
      m_profile_name("shell.profile.name"),
      m_profile_aka("shell.profile.aka"),
      m_profile_emails("shell.profile.emails"),
      m_profile_contact_caption("shell.profile.contact.caption"),
      m_profile_contact("shell.profile.contact"),
      m_profile_phones("shell.profile.phones"),
      m_profile_usernames("shell.profile.usernames"),
      m_profile_places("shell.profile.places"),
      m_profile_year_caption("shell.profile.year.caption"),
      m_profile_year("shell.profile.year"),
      m_profile_residency_caption("shell.profile.residency.caption"),
      m_profile_residency("shell.profile.residency"),
      m_profile_actions("shell.profile.actions", Gtk::Orientation::HORIZONTAL, 8),
      m_profile_save("shell.profile.save"),
      m_profile_status("shell.profile.status"),
      m_state_lock(paths::lock_file()) {
    set_name("shell");
}

// The dialog is a member and outlives nothing: if it is still on screen when
// the main window goes away, hide it first rather than destroying a visible
// top-level.
Shell::~Shell() {
    m_add_dialog.set_visible(false);
    m_egress_dialog.set_visible(false);
    m_allowance_dialog.set_visible(false);
    m_mail_dialog.set_visible(false);
    // And this one, before anything it holds goes away: hiding is what clears
    // the two broker pages it may still be carrying.
    m_teach_dialog.set_visible(false);
    m_paste_dialog.set_visible(false);   // likewise: it may hold a pasted page
    // A check may still be in flight. Joining is not politeness: the worker
    // writes into members of this object, and letting it outlive the window
    // is a write into freed memory. It cannot be cancelled -- it is two round
    // trips on a timeout -- so the window waits for it.
    if (m_check_worker.joinable()) m_check_worker.join();
    // A message in flight is waited for and then written down: the answer to
    // "did it go" must not depend on when the window was closed.
    if (m_mailing) on_mail_done();
}

// The ordered pass: construct -> name/register (done by Named<W> in the ctor)
// -> bind. Nothing here does real work; each step delegates to its category.
void Shell::build_ui() {
    if (auto lg = log::get(log::Area::Shell)) lg->info("building ui");
    // Before the first read. `--run-due` holds this only while it reads or saves,
    // so a short wait outlasts it. Failing is not fatal: a window that will not
    // open is worse than the overlap.
    for (int i = 0; i < 20 && !m_state_lock.try_acquire(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (!m_state_lock.held())
        if (auto lg = log::get(log::Area::App))
            lg->warn("another delr is using the state files");
    build_shell();
    build_pages();
    build_trend_page();
    build_profile_page();
    bind_actions();
    on_reload_roster();   // first paint from disk
    on_reload_rules();    // before the cases: the maintenance line reads it
    on_reload_statutes(); // and the law table, which nothing else depends on
    on_reload_cases();
    // Before the egress reload, because the cases page's account of what a
    // check can currently prove depends on whether there is a profile to
    // prove it with.
    on_reload_profile();
    on_reload_egress();   // last: it decides whether the check button is live
    on_reload_mail();
    on_reload_allowance();
}

}  // namespace delr
