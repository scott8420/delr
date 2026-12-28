#pragma once
#include "widgets/Widgets.hpp"
#include "core/Case.hpp"
#include "core/PageRules.hpp"

#include <gtkmm/window.h>

#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// PasteDialog -- check a listing from a page the user copied.
//
// Some sites refuse every program and serve every browser, so a rule taught
// from a pasted page could never be used on them: the check that would run it
// is a fetch, and the fetch is what they refuse. Here the page arrives on the
// clipboard and is judged by the same `core::page_check`.
//
// The dialog decides nothing. What the page says is `page_check`; whether that
// is worth recording is `pasted_verdict_counts`; what it does to the case is
// `apply_pasted`. This file shows the listing's address, takes the page, and
// prints the verdict before anything is recorded.
//
// The tick box is the one thing delr has to take on trust. A fetch knows which
// address it read and when; a clipboard does not, so the person says so.
//
// Hiding CLEARS, as in the other windows. This one holds a broker's page about
// the user and their own search terms. The text box's undo history is off for
// the same reason: it would keep the page after the box was emptied.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr {

class PasteDialog : public Gtk::Window {
public:
    PasteDialog();
    ~PasteDialog() override;

    // Snapshots, for the reason the other windows take them: the Shell's tables
    // can be reloaded from the menu while this is up.
    void open(Gtk::Window& parent, const std::string& broker_name,
              const core::Case& k, const core::PageRule& rule,
              const core::PageNeedles& needles, const std::string& today);

    // The case, and what its page said. Never the page.
    sigc::signal<void(std::string, core::PageVerdict)>& signal_pasted() {
        return m_pasted;
    }

private:
    void build();
    void bind();
    void judge();            // re-read the box; repaint the verdict and Record
    void on_record();
    void on_hidden();

    widgets::Box            m_root, m_buttons;
    widgets::Label          m_lede;
    widgets::Reported       m_address;
    widgets::ScrolledWindow m_scroll;
    widgets::TextView       m_page;
    widgets::Reported       m_verdict;
    widgets::CheckButton    m_vouch;
    widgets::Button         m_close, m_record;

    // Cleared on hide.
    core::Case        m_case;
    core::PageRule    m_rule;
    core::PageNeedles m_needles;
    std::string       m_today;
    core::PageVerdict m_judged = core::PageVerdict::Empty;

    sigc::signal<void(std::string, core::PageVerdict)> m_pasted;
};

}  // namespace delr
