#pragma once
#include "widgets/Widgets.hpp"
#include "core/Mail.hpp"
#include "core/Profile.hpp"

#include <gtkmm/passwordentry.h>
#include <gtkmm/window.h>

#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// MailDialog -- the mailbox delr sends from.
//
// The address and server go back to the Shell to be saved. The password goes
// straight to the desktop keyring from here and is never handed on: no signal
// carries it, no file holds it, and the box is emptied when the window hides.
// It is never shown again either, only whether one is stored.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr {

class MailDialog : public Gtk::Window {
public:
    MailDialog();
    ~MailDialog() override;

    void open(Gtk::Window& parent, const core::MailSettings& now,
              const core::Profile& profile);

    sigc::signal<void(core::MailSettings)>& signal_saved()   { return m_saved; }
    sigc::signal<void()>&                   signal_removed() { return m_removed; }
    // Send a message from the mailbox to itself, with what is saved.
    sigc::signal<void()>&                   signal_test()    { return m_test_sig; }
    void show_result(const std::string& text);

private:
    void build();
    void bind();
    void edited();    // a box changed: the last result is about the old ones
    void refresh();
    void on_save();
    core::MailSettings read() const;

    using PasswordEntry = widgets::Named<Gtk::PasswordEntry>;

    widgets::Box      m_root, m_server_row, m_buttons;
    widgets::Label    m_prompt, m_address_label, m_server_label, m_port_label,
                      m_sign_in_label, m_sign_in_note, m_password_label,
                      m_keep, m_next;
    widgets::Reported m_notes, m_result;
    widgets::Entry    m_address, m_sign_in, m_server, m_port;
    PasswordEntry     m_password;
    widgets::Button   m_remove, m_test, m_close, m_save;

    core::MailSettings m_now;       // what is saved
    core::Profile      m_profile;   // cleared on hide

    sigc::signal<void(core::MailSettings)> m_saved;
    sigc::signal<void()> m_removed, m_test_sig;
};

}  // namespace delr
