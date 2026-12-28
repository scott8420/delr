// MailDialog -- one mailbox, and its password into the keyring. See the header.
#include "MailDialog.hpp"
#include "Keyring.hpp"

#include <gtkmm/eventcontrollerkey.h>

#include <algorithm>
#include <cstdlib>

namespace delr {

MailDialog::MailDialog()
    : m_root("mail.root", Gtk::Orientation::VERTICAL, 8),
      m_server_row("mail.server.row", Gtk::Orientation::HORIZONTAL, 8),
      m_buttons("mail.buttons", Gtk::Orientation::HORIZONTAL, 8),
      m_prompt("mail.prompt"),
      m_address_label("mail.address.label"),
      m_server_label("mail.server.label"),
      m_port_label("mail.port.label"),
      m_sign_in_label("mail.sign_in.label"),
      m_password_label("mail.password.label"),
      m_keep("mail.keep"),
      m_notes("mail.notes"),
      m_result("mail.result"),
      m_address("mail.address"),
      m_sign_in("mail.sign_in"),
      m_server("mail.server"),
      m_port("mail.port"),
      m_password("mail.password"),
      m_remove("mail.remove", "Remove mailbox"),
      m_test("mail.test", "Send myself a test"),
      m_close("mail.close", "Close"),
      m_save("mail.save", "Save") {
    set_name("mail");
    build();
    bind();
}

MailDialog::~MailDialog() = default;

void MailDialog::build() {
    set_title("Mailbox delr sends from");
    set_default_size(560, -1);
    set_modal(true);
    set_hide_on_close(true);
    m_root.set_margin(16);

    for (auto* l : {&m_prompt, &m_address_label, &m_server_label, &m_port_label,
                    &m_sign_in_label, &m_password_label, &m_keep}) {
        l->set_wrap(true);
        l->set_xalign(0.0f);
    }
    m_prompt.set_text(
        "Use an address made only for this, such as a free mailbox or an iCloud "
        "alias. Every company delr writes to will see it, and their replies "
        "arrive there.");
    m_address_label.set_text("Address");
    m_server_label.set_text("Outgoing server");
    m_port_label.set_text("Port");
    m_sign_in_label.set_text("Sign-in, only if the address above is an alias");
    m_sign_in.set_placeholder_text("The main address of the account. Companies are not told it");
    m_password_label.set_text("App password");
    m_keep.add_css_class("dim-label");
    m_keep.set_text(
        "An app password is a separate password your provider makes for one "
        "program. For iCloud, create one at account.apple.com under Sign-In and "
        "Security. For Gmail, turn on 2-Step Verification, then use "
        "myaccount.google.com/apppasswords. It is kept in your desktop's "
        "keyring, never in delr's files.");

    m_address.set_input_purpose(Gtk::InputPurpose::EMAIL);
    m_sign_in.set_input_purpose(Gtk::InputPurpose::EMAIL);
    m_server.set_hexpand(true);
    m_port.set_max_width_chars(5);
    m_port.set_width_chars(5);
    m_password.set_show_peek_icon(true);

    m_server_row.append(m_server);
    m_server_row.append(m_port_label);
    m_server_row.append(m_port);

    m_save.add_css_class("suggested-action");
    m_buttons.set_halign(Gtk::Align::END);
    m_buttons.append(m_remove);
    m_buttons.append(m_test);
    m_buttons.append(m_close);
    m_buttons.append(m_save);

    m_root.append(m_prompt);
    m_root.append(m_address_label);
    m_root.append(m_address);
    m_root.append(m_server_label);
    m_root.append(m_server_row);
    m_root.append(m_sign_in_label);
    m_root.append(m_sign_in);
    m_root.append(m_password_label);
    m_root.append(m_password);
    m_root.append(m_keep);
    m_root.append(m_notes);
    m_root.append(m_result);
    m_root.append(m_buttons);
    set_child(m_root);
}

void MailDialog::bind() {
    m_close.signal_clicked().connect([this] { set_visible(false); });
    m_save.signal_clicked().connect(sigc::mem_fun(*this, &MailDialog::on_save));
    m_test.signal_clicked().connect([this] {
        show_result("Sending a test through the tunnel…");
        m_test.set_sensitive(false);
        m_test_sig.emit();
    });
    m_remove.signal_clicked().connect([this] {
        const bool gone = keyring::forget(m_now.login());
        m_removed.emit();
        m_now = core::MailSettings{};
        m_address.set_text("");
        m_sign_in.set_text("");
        m_server.set_text("");
        m_password.set_text("");
        refresh();
        show_result(gone ? "Removed. delr can no longer send."
                         : "Removed from delr, but the keyring would not delete "
                           "the password. Look for “delr mailbox” there.");
    });
    m_address.signal_changed().connect([this] {
        const core::MailServer g = core::mail_server_guess(m_address.get_text());
        if (!g.host.empty()) {
            m_server.set_text(g.host);
            m_port.set_text(std::to_string(g.port));
        }
        refresh();
    });
    m_sign_in.signal_changed().connect(sigc::mem_fun(*this, &MailDialog::refresh));
    m_server.signal_changed().connect(sigc::mem_fun(*this, &MailDialog::refresh));
    m_port.signal_changed().connect(sigc::mem_fun(*this, &MailDialog::refresh));
    m_password.property_text().signal_changed().connect(
        sigc::mem_fun(*this, &MailDialog::refresh));
    signal_hide().connect([this] {
        m_password.set_text("");
        m_sign_in.set_text("");
        m_profile = core::Profile{};
        m_result.set_text("");
    });

    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect(
        [this](guint keyval, guint, Gdk::ModifierType) {
            if (keyval == GDK_KEY_Escape) { set_visible(false); return true; }
            return false;
        }, false);
    add_controller(keys);
}

void MailDialog::open(Gtk::Window& parent, const core::MailSettings& now,
                      const core::Profile& profile) {
    m_now     = now;
    m_profile = profile;
    m_address.set_text(now.address);
    m_sign_in.set_text(now.sign_in);
    m_server.set_text(now.server);
    m_port.set_text(std::to_string(now.port));
    m_password.set_text("");
    m_result.set_text("");
    refresh();
    if (!keyring::available())
        show_result("This build has no keyring support, so a mailbox cannot be "
                    "saved. Run ./setup-dev.sh, then ./build.sh again.");
    set_transient_for(parent);
    set_focus(m_address);
    present();
}

core::MailSettings MailDialog::read() const {
    core::MailSettings s;
    s.address = m_address.get_text();
    s.sign_in = m_sign_in.get_text();
    s.server  = m_server.get_text();
    s.port    = std::atoi(m_port.get_text().c_str());
    return s;
}

void MailDialog::refresh() {
    const core::MailSettings s = read();
    const bool saved = core::mail_settings_validate(m_now).empty();
    const bool same  = saved && s.address == m_now.address &&
                       s.sign_in == m_now.sign_in &&
                       s.server == m_now.server && s.port == m_now.port;
    const bool stored = saved && s.login() == m_now.login();
    const bool typed = !m_password.get_text().empty();

    m_password.property_placeholder_text() =
        stored ? "Stored. Type to replace it" : "";

    std::string notes;
    if (!s.address.empty())
        for (const auto& n : core::mail_settings_notes(s, m_profile))
            notes += (notes.empty() ? "" : "\n") + n;
    m_notes.set_text(notes);
    m_notes.set_visible(!notes.empty());

    // A new sign-in needs its own password; the stored one is another account's.
    m_save.set_sensitive(keyring::available() &&
                         core::mail_settings_validate(s).empty() &&
                         (typed || (stored && !same)));
    m_test.set_sensitive(same && !typed);
    m_remove.set_sensitive(saved);
}

void MailDialog::on_save() {
    const core::MailSettings s = read();
    std::string pw = m_password.get_text();
    if (!pw.empty()) {
        // Google shows it in four groups; the spaces are for reading only.
        if (s.server == "smtp.gmail.com")
            pw.erase(std::remove(pw.begin(), pw.end(), ' '), pw.end());
        if (!keyring::store(s.login(), pw)) {
            show_result("The keyring would not take the password, so nothing was "
                        "saved. It may be locked.");
            return;
        }
    }
    if (!m_now.address.empty() && m_now.login() != s.login())
        keyring::forget(m_now.login());
    m_password.set_text("");
    m_now = s;
    m_saved.emit(s);
    refresh();
}

void MailDialog::show_result(const std::string& text) {
    m_result.set_text(text);
    refresh();
}

}  // namespace delr
