#pragma once
#include "widgets/Widgets.hpp"
#include "core/Allowance.hpp"

#include <gtkmm/window.h>

#include <cstdint>
#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// AllowanceDialog -- what delr may do on its own, and for how long.
//
// Two questions and a line saying what is in force now. The rules are
// core/Allowance's; this file arranges the choices and hands one grant back.
//
// The mail choices are shown and cannot be picked. Leaving them out would hide
// where the scale goes; letting them be ticked would take permission for
// something that does not exist yet. Whether they can be picked is asked of
// `reach_built`, not decided here.
//
// Hide on close, like the others. It holds nothing about the person.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr {

// What is in force, in one sentence. Shared with the line on the Cases page so
// the two cannot describe the same grant differently.
std::string allowance_text(const core::Allowance& a, std::int64_t now_s);

class AllowanceDialog : public Gtk::Window {
public:
    AllowanceDialog();
    ~AllowanceDialog() override;

    void open(Gtk::Window& parent, const core::Allowance& now, std::int64_t now_s);

    sigc::signal<void(core::Allowance)>& signal_saved() { return m_saved; }

private:
    void build();
    void bind();
    void refresh();
    void on_save();

    widgets::Box      m_root, m_time_box, m_buttons;
    widgets::Label    m_prompt, m_reach_label, m_mail_note, m_time_label, m_limits;
    widgets::Reported m_now;

    widgets::CheckButton m_ask, m_watch, m_follow, m_full;
    widgets::CheckButton m_day, m_week, m_month, m_standing;

    widgets::Button m_close, m_save;

    sigc::signal<void(core::Allowance)> m_saved;
};

}  // namespace delr
