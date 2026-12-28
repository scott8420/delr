// AllowanceDialog -- two questions and one grant. See the header.
#include "AllowanceDialog.hpp"

#include <glibmm/datetime.h>
#include <gtkmm/eventcontrollerkey.h>

#include <chrono>

namespace delr {

std::string allowance_text(const core::Allowance& a, std::int64_t now_s) {
    if (core::allowance_in_force(a, now_s)) {
        const std::string what =
            core::allowance_may(a, core::Act::SendFollowUp, now_s)
                ? "delr rechecks due listings and sends follow-ups on its own"
                : "delr rechecks due listings on its own";
        if (a.standing) return what + ", until you turn it off.";
        return what + ", until " +
               std::string(Glib::DateTime::create_now_local(a.until)
                               .format("%Y-%m-%d %H:%M")) + ".";
    }
    if (core::allowance_expired(a, now_s))
        return "The time you allowed has run out, so delr does nothing on its own.";
    return "delr does nothing on its own.";
}

AllowanceDialog::AllowanceDialog()
    : m_root("allowance.root", Gtk::Orientation::VERTICAL, 8),
      m_time_box("allowance.time.box", Gtk::Orientation::VERTICAL, 4),
      m_buttons("allowance.buttons", Gtk::Orientation::HORIZONTAL, 8),
      m_prompt("allowance.prompt"),
      m_reach_label("allowance.reach.label"),
      m_mail_note("allowance.mail.note"),
      m_time_label("allowance.time.label"),
      m_limits("allowance.limits"),
      m_now("allowance.now"),
      m_ask("allowance.r.ask", "Nothing. I start everything myself"),
      m_watch("allowance.r.watch", "Recheck my listings when they come due"),
      m_follow("allowance.r.follow",
               "Also send a follow-up when a company misses its deadline"),
      m_day("allowance.t.day", "For one day"),
      m_week("allowance.t.week", "For one week"),
      m_month("allowance.t.month", "For 30 days"),
      m_standing("allowance.t.standing", "Until I turn it off"),
      m_close("allowance.close", "Cancel"),
      m_save("allowance.save", "Save") {
    set_name("allowance");
    build();
    bind();
}

AllowanceDialog::~AllowanceDialog() = default;

void AllowanceDialog::build() {
    set_title("What delr may do on its own");
    set_default_size(540, -1);
    set_modal(true);
    set_hide_on_close(true);
    m_root.set_margin(16);

    for (auto* l : {&m_prompt, &m_reach_label, &m_mail_note, &m_time_label, &m_limits}) {
        l->set_wrap(true);
        l->set_xalign(0.0f);
    }

    m_prompt.add_css_class("dim-label");
    m_prompt.set_text("Right now:");
    m_reach_label.set_markup("<b>delr may, without asking me first:</b>");
    m_time_label.set_markup("<b>For how long:</b>");

    m_watch.set_group(m_ask);
    m_follow.set_group(m_ask);
    m_week.set_group(m_day);
    m_month.set_group(m_day);
    m_standing.set_group(m_day);

    m_mail_note.add_css_class("dim-label");
    m_mail_note.set_margin_start(24);

    m_limits.add_css_class("dim-label");
    m_limits.set_text(
        "This works while delr is open, and on a timer if you set one up. Everything goes through your "
        "tunnel or does not go, and is marked in the history as delr's own. "
        "Listings delr has no page rule for are left for you.");

    m_time_box.append(m_time_label);
    m_time_box.append(m_day);
    m_time_box.append(m_week);
    m_time_box.append(m_month);
    m_time_box.append(m_standing);
    m_time_box.set_margin_top(8);

    m_save.add_css_class("suggested-action");
    m_buttons.set_halign(Gtk::Align::END);
    m_buttons.append(m_close);
    m_buttons.append(m_save);

    m_root.append(m_prompt);
    m_root.append(m_now);
    m_root.append(m_reach_label);
    m_root.append(m_ask);
    m_root.append(m_watch);
    m_root.append(m_follow);
    m_root.append(m_mail_note);
    m_root.append(m_time_box);
    m_root.append(m_limits);
    m_root.append(m_buttons);
    set_child(m_root);
}

void AllowanceDialog::bind() {
    m_close.signal_clicked().connect([this] { set_visible(false); });
    m_save.signal_clicked().connect(sigc::mem_fun(*this, &AllowanceDialog::on_save));
    m_ask.signal_toggled().connect(sigc::mem_fun(*this, &AllowanceDialog::refresh));

    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect(
        [this](guint keyval, guint, Gdk::ModifierType) {
            if (keyval == GDK_KEY_Escape) { set_visible(false); return true; }
            return false;
        }, false);
    add_controller(keys);
}

void AllowanceDialog::open(Gtk::Window& parent, const core::Allowance& now,
                           std::int64_t now_s, bool mailbox) {
    m_follow.set_sensitive(mailbox);
    m_mail_note.set_text(
        mailbox ? "Only where delr sent the first request, and once per missed "
                  "deadline. delr cannot read replies, so record them or it may "
                  "chase a company that answered. You still send every first "
                  "request yourself."
                : "Set up a mailbox first, from “Mailbox…” in the menu.");

    m_now.set_text(allowance_text(now, now_s));

    const bool live = core::allowance_in_force(now, now_s);
    auto& chosen = !live ? m_ask
                   : now.reach == core::Reach::FollowUp && mailbox ? m_follow
                                                                   : m_watch;
    chosen.set_active(true);
    // The timed choices restart from now, so a live timed grant cannot be shown
    // as one of them exactly. A week is a middling place to start; only a
    // standing grant is shown as itself.
    (live && now.standing ? m_standing : m_week).set_active(true);

    refresh();
    set_transient_for(parent);
    // Before present(): otherwise the first focus lands on the selectable line
    // at the top and shows its text highlighted.
    set_focus(chosen);
    present();
}

void AllowanceDialog::refresh() { m_time_box.set_sensitive(!m_ask.get_active()); }

void AllowanceDialog::on_save() {
    core::Reach r = core::Reach::Ask;
    if (m_watch.get_active())  r = core::Reach::Watch;
    if (m_follow.get_active()) r = core::Reach::FollowUp;

    int days = 7;
    if (m_day.get_active())      days = 1;
    if (m_month.get_active())    days = 30;
    if (m_standing.get_active()) days = 0;

    // The clock is read when Save is pressed, not when the window opened: it
    // may have been sitting there an hour.
    const std::int64_t now_s =
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    m_saved.emit(core::allowance_grant(r, days, now_s));
    set_visible(false);
}

}  // namespace delr
