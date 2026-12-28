// Bindings -- what's wired to what. Actions only; the bodies are handlers.
#include "Shell.hpp"

#include <glibmm/main.h>

namespace delr {

void Shell::bind_actions() {
    add_action("add-case",      sigc::mem_fun(*this, &Shell::on_add_case));
    add_action("reload-roster", sigc::mem_fun(*this, &Shell::on_reload_roster));
    add_action("reload-cases",  sigc::mem_fun(*this, &Shell::on_reload_cases));
    add_action("reload-rules",  sigc::mem_fun(*this, &Shell::on_reload_rules));
    add_action("reload-statutes", sigc::mem_fun(*this, &Shell::on_reload_statutes));
    add_action("reload-profile",sigc::mem_fun(*this, &Shell::on_reload_profile));
    add_action("save-profile",  sigc::mem_fun(*this, &Shell::on_save_profile));
    // Kept, rather than fired and forgotten: this action is the check
    // button's enabled state, and `refresh_check_button` turns it on and off.
    m_check_action =
        add_action("check-now", sigc::mem_fun(*this, &Shell::on_check_now));
    m_check_action->set_enabled(false);   // nothing selected, no policy read yet
    // Kept for the same reason and gated more loosely: a selected case is all
    // it needs. See `refresh_compose_button`.
    m_compose_action =
        add_action("compose", sigc::mem_fun(*this, &Shell::on_compose));
    m_compose_action->set_enabled(false);
    // Gated the same way, and for the same reason: teaching opens no socket.
    // It is the one thing a user can still do for a broker that walls the
    // tunnel outright, so gating it on the tunnel would be exactly backwards.
    m_teach_action =
        add_action("teach", sigc::mem_fun(*this, &Shell::on_teach));
    m_teach_action->set_enabled(false);
    // Opens no socket either, but needs a rule to read the page with.
    m_paste_action =
        add_action("paste", sigc::mem_fun(*this, &Shell::on_paste));
    m_paste_action->set_enabled(false);
    // Gated more tightly than the other three, and it is the only gate on this
    // row that reads the case rather than the selection: a reply to a request
    // that never went out is a reply to nothing, and `apply_replied` would
    // refuse it silently. See `refresh_reply_button`.
    m_reply_action =
        add_action("reply", sigc::mem_fun(*this, &Shell::on_reply));
    m_reply_action->set_enabled(false);
    // The panel's switch. A STATEFUL action, because the titlebar toggle has
    // to be able to show what the state is -- a plain action would leave the
    // button and the panel free to disagree about whether help is showing.
    {
        auto a = add_action_bool("toggle-panel", [this]() {
            auto act = std::dynamic_pointer_cast<Gio::SimpleAction>(
                lookup_action("toggle-panel"));
            if (!act) return;
            bool on = false;
            act->get_state(on);
            act->set_state(Glib::Variant<bool>::create(!on));
            m_panel.set_visible(!on);
        }, true);
        (void)a;
    }
    add_action("egress",        sigc::mem_fun(*this, &Shell::on_egress_settings));
    add_action("mailbox",       sigc::mem_fun(*this, &Shell::on_mail_settings));
    add_action("allowance",     sigc::mem_fun(*this, &Shell::on_allowance_settings));
    add_action("dump-registry", sigc::mem_fun(*this, &Shell::on_dump_registry));
    add_action("about",         sigc::mem_fun(*this, &Shell::on_about));
    add_action("quit",          sigc::mem_fun(*this, &Shell::on_quit));

    // The dialog hands back a case; the Shell owns the file and the repaint.
    // Wired here rather than in the dialog's ctor because this is where "what
    // is wired to what" lives, and the answer is a fact about the Shell.
    m_add_dialog.signal_committed().connect(
        sigc::mem_fun(*this, &Shell::on_case_committed));

    // Same seam: the settings window edits a copy and hands one back; the
    // Shell owns the path and the pump.
    m_egress_dialog.signal_saved().connect(
        sigc::mem_fun(*this, &Shell::on_egress_saved));

    m_allowance_dialog.signal_saved().connect(
        sigc::mem_fun(*this, &Shell::on_allowance_saved));
    m_mail_dialog.signal_saved().connect(sigc::mem_fun(*this, &Shell::on_mail_saved));
    m_mail_dialog.signal_removed().connect(
        [this] { on_mail_saved(core::MailSettings{}); });
    m_mail_dialog.signal_test().connect(sigc::mem_fun(*this, &Shell::on_mail_test));
    m_compose_dialog.signal_send().connect(
        sigc::mem_fun(*this, &Shell::on_send_request));
    m_mail_done.connect(sigc::mem_fun(*this, &Shell::on_mail_done));
    // How delr gets a turn when nobody has pressed anything. The tick asks
    // whether it may each time; the timer itself grants nothing.
    Glib::signal_timeout().connect_seconds(
        sigc::mem_fun(*this, &Shell::on_unattended_tick), 120);

    // Third instance of the same seam: the window drafts, the user sends, and
    // the Shell is what writes down that they said they did.
    m_compose_dialog.signal_filed().connect(
        sigc::mem_fun(*this, &Shell::on_request_filed));

    // Fourth instance of the same seam, and the first where what comes back is
    // an ASSET rather than a fact about the user: the window authors a rule,
    // and the Shell owns which of the two rules files it lands in.
    m_teach_dialog.signal_taught().connect(
        sigc::mem_fun(*this, &Shell::on_rule_taught));

    // Fifth instance, and the mirror of the third: ComposeDialog reports that
    // something left, this one reports that something came back. Neither is
    // witnessed by delr and both are written down as a person's claim.
    m_reply_dialog.signal_replied().connect(
        sigc::mem_fun(*this, &Shell::on_reply_recorded));

    // The window judges a pasted page with the core's own `page_check` and hands
    // back the verdict. The page itself never leaves that window.
    m_paste_dialog.signal_pasted().connect(
        sigc::mem_fun(*this, &Shell::on_page_pasted));

    // The panel's own button. The panel knows what the button SAYS; the Shell
    // decides what it opens -- same seam as every dialog above it.
    m_panel.shape_button().signal_clicked().connect(
        sigc::mem_fun(*this, &Shell::on_show_shape));

    // The check's two wires. The row selection decides WHICH case the button
    // acts on, so picking a row is what turns the button on; the dispatcher is
    // how a finished worker gets back onto the main thread, and connecting it
    // here rather than where the thread starts keeps "what is wired to what"
    // answerable from one file.
    m_cases_list.signal_selected_rows_changed().connect(
        sigc::mem_fun(*this, &Shell::on_case_selected));
    m_check_done.connect(sigc::mem_fun(*this, &Shell::on_check_done));

    // ── keys ────────────────────────────────────────────────────────────────
    // Accelerators belong to the APPLICATION, not the window -- the action is
    // still win.*, but only the application can bind a key to it.
    //
    // Bound HERE and not in the menu model, and that is the reason they are
    // worth the lines: GTK reads these back when it builds the popover, so
    // every item shows its key beside it. A menu that teaches its own
    // shortcuts is the cheapest form of the thing s12 found missing -- the
    // app saying out loud what it can do.
    //
    // Conventional keys, deliberately: Ctrl+N to make one, Ctrl+comma for
    // settings, F5 to reload, Ctrl+Q to leave. A privacy tool asking someone
    // to learn a private idiom spends trust it needs elsewhere.
    if (auto app = get_application()) {
        app->set_accels_for_action("win.add-case",   {"<Control>n"});
        app->set_accels_for_action("win.check-now",  {"<Control>Return"});
        app->set_accels_for_action("win.egress",     {"<Control>comma"});
        // The one key everybody already knows means "write what I typed".
        app->set_accels_for_action("win.save-profile", {"<Control>s"});
        // The caseload is the table a user edits by hand; the other two get
        // the same key with a modifier rather than three unrelated keys.
        app->set_accels_for_action("win.reload-cases",  {"F5"});
        app->set_accels_for_action("win.reload-roster", {"<Shift>F5"});
        // The key every application on this desktop uses for "explain
        // yourself". Costs nothing and is the first thing a lost user presses.
        app->set_accels_for_action("win.toggle-panel", {"F1"});
        app->set_accels_for_action("win.quit",       {"<Control>q"});
    }
}

}  // namespace delr
