// PasteDialog -- one text box and what delr makes of it. No judgments here; see
// the header.
#include "PasteDialog.hpp"

#include <gtkmm/eventcontrollerkey.h>

namespace delr {

PasteDialog::PasteDialog()
    : m_root("paste.root", Gtk::Orientation::VERTICAL, 8),
      m_buttons("paste.buttons", Gtk::Orientation::HORIZONTAL, 8),
      m_lede("paste.lede"),
      m_address("paste.address"),
      m_scroll("paste.page.scroll"),
      m_page("paste.page"),
      m_verdict("paste.verdict"),
      m_vouch("paste.vouch", "I copied this page from that address today"),
      m_close("paste.close", "Close"),
      m_record("paste.record", "Record this") {
    set_name("paste");
    build();
    bind();
}

PasteDialog::~PasteDialog() = default;

void PasteDialog::build() {
    set_title("Check a pasted page");
    set_default_size(640, 560);
    set_modal(true);
    set_hide_on_close(true);   // and hiding CLEARS -- see the header

    m_root.set_margin(16);

    m_lede.set_wrap(true);
    m_lede.set_xalign(0.0f);
    m_lede.add_css_class("dim-label");
    m_lede.set_text(
        "Open this address in your browser, select the whole page, copy it, and "
        "paste it below. delr sends nothing and does not keep the page.");

    // A listing address is one long unbroken word.
    m_address.set_wrap_mode(Pango::WrapMode::WORD_CHAR);

    m_page.set_wrap_mode(Gtk::WrapMode::WORD_CHAR);
    m_page.get_buffer()->set_enable_undo(false);
    m_scroll.set_child(m_page);
    m_scroll.set_policy(Gtk::PolicyType::AUTOMATIC, Gtk::PolicyType::AUTOMATIC);
    m_scroll.set_has_frame(true);
    m_scroll.set_vexpand(true);
    m_scroll.set_min_content_height(200);

    m_record.add_css_class("suggested-action");
    m_buttons.set_halign(Gtk::Align::END);
    m_buttons.append(m_close);
    m_buttons.append(m_record);

    m_root.append(m_lede);
    m_root.append(m_address);
    m_root.append(m_scroll);
    m_root.append(m_verdict);
    m_root.append(m_vouch);
    m_root.append(m_buttons);
    set_child(m_root);
}

void PasteDialog::bind() {
    m_page.get_buffer()->signal_changed().connect(
        sigc::mem_fun(*this, &PasteDialog::judge));
    m_vouch.signal_toggled().connect(sigc::mem_fun(*this, &PasteDialog::judge));
    m_close.signal_clicked().connect([this] { set_visible(false); });
    m_record.signal_clicked().connect(sigc::mem_fun(*this, &PasteDialog::on_record));
    signal_hide().connect(sigc::mem_fun(*this, &PasteDialog::on_hidden));

    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect(
        [this](guint keyval, guint, Gdk::ModifierType) {
            if (keyval == GDK_KEY_Escape) { set_visible(false); return true; }
            return false;
        }, false);
    add_controller(keys);
}

void PasteDialog::open(Gtk::Window& parent, const std::string& broker_name,
                       const core::Case& k, const core::PageRule& rule,
                       const core::PageNeedles& needles, const std::string& today) {
    m_case    = k;
    m_rule    = rule;
    m_needles = needles;
    m_today   = today;

    set_title("Check a pasted page — " + broker_name);
    m_address.set_text(k.url);
    m_vouch.set_active(false);
    m_page.get_buffer()->set_text("");
    judge();

    set_transient_for(parent);
    present();
    m_page.grab_focus();
}

void PasteDialog::judge() {
    const std::string body = m_page.get_buffer()->get_text();
    m_judged = body.empty() ? core::PageVerdict::Empty
                            : core::page_check(&m_rule, 200, body, m_needles);
    const bool counts = core::pasted_verdict_counts(m_judged);

    std::string s;
    if (!body.empty()) s = core::pasted_verdict_text(m_judged);
    if (counts && m_judged == core::PageVerdict::Absent) {
        // What Record will DO, asked of the core rather than worked out here.
        const core::Case after =
            core::apply_pasted(m_case, m_judged, m_today, 45);
        if (after.clean_absences == m_case.clean_absences)
            s += " delr already has a look from today, so this will not count as "
                 "a second one.";
        else if (core::promotion_for(after) == core::Promotion::Removed)
            s += " Recording it closes the case, marked page-pasted.";
        else if (m_case.status != core::Status::Removed)
            s += " Closing the case takes one more, on another day.";
    }
    m_verdict.set_text(s);

    m_vouch.set_sensitive(counts);
    m_record.set_sensitive(counts && m_vouch.get_active());
}

void PasteDialog::on_record() {
    if (!core::pasted_verdict_counts(m_judged) || !m_vouch.get_active()) return;
    m_pasted.emit(m_case.id, m_judged);
    set_visible(false);
}

void PasteDialog::on_hidden() {
    // The snapshots first: emptying the box re-judges, and there should be
    // nothing left for it to judge with.
    m_case    = core::Case{};
    m_rule    = core::PageRule{};
    m_needles = core::PageNeedles{};
    m_today.clear();
    m_address.set_text("");
    m_vouch.set_active(false);
    m_page.get_buffer()->set_text("");
}

}  // namespace delr
