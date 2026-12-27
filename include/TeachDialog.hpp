#pragma once
#include "widgets/Widgets.hpp"
#include "core/Broker.hpp"
#include "core/PageRules.hpp"
#include "core/Teach.hpp"

#include <gtkmm/window.h>
#include <gtkmm/stringlist.h>

#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// TeachDialog -- the window that closes the gap s15 named.
//
// Until this existed, a page rule was authored with curl, grep and a text
// editor. s15 called that "gobbly-goop to a user" and every handoff since has
// carried it as the one code-shaped thing standing between the app and
// somebody who is not us. This is that window.
//
// THE DIALOG DECIDES NOTHING. Which phrases may be markers, which page each
// list is judged against, whether the rule works, what may be saved -- all of
// it is `core/Teach`, which is pure and exercised headless. This file captures
// a page, arranges labels, and reports what the core said. The moment a
// judgment starts being written here it belongs in Teach.cpp and comes back as
// a `MarkerProblem` or a `Readiness`.
//
// ── PASTE, NOT FETCH, AND ON PURPOSE ─────────────────────────────────────────
// There is no "fetch it for me" button, and its absence is a finding rather
// than a gap. Of the three walls this project has actually hit, two of them --
// FastPeopleSearch refusing the exit address, Spokeo refusing libcurl -- serve
// nothing a fetch can read while serving the page perfectly well to a browser
// on the same tunnel. A teaching window that could only learn from pages
// libcurl can reach would refuse to teach exactly the brokers most in need of
// teaching.
//
// Pasting also costs the broker nothing. The user is already on that page in
// their own browser -- that is how they found the listing in the first place,
// because discovery is a human task here -- so a capture is a clipboard
// operation and not a second recorded visit from their exit address.
//
// ── HIDING CLEARS, AND HERE IT MATTERS MOST ──────────────────────────────────
// Hide on close, like the other three windows. The corollary is sharper for
// this one than for any of them: a hidden AddCaseDialog holds a URL and a
// hidden ComposeDialog holds a name and a reply address, but a hidden
// TeachDialog would hold TWO WHOLE BROKER PAGES about the user -- addresses,
// relatives, phone numbers, the lot -- plus the user's own needles alongside
// them. That is the densest PII this program ever assembles in one place, and
// it exists for as long as the window is open and not one moment longer.
//
// The page never reaches the rule either, and that is the core's job rather
// than this file's: `teach_marker_problem` refuses any phrase carrying one of
// the user's own terms, which is what makes the authored rules file shareable
// instead of secret. See `core/Teach`'s header, and `paths::rules_local_file`.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr {

class TeachDialog : public Gtk::Window {
public:
    TeachDialog();
    ~TeachDialog() override;

    // Open against a snapshot, like every other dialog here. `broker_id` is
    // where the dropdown starts -- normally the selected case's broker -- and
    // the user may change it, because the window is also the way to teach a
    // broker no case has pointed at yet.
    //
    // `rules` is consulted for an EXISTING rule on that broker: re-teaching a
    // rotted rule starts from what is there rather than from nothing.
    //
    // `needles` is the user's own terms. PII, held only while the window is
    // open, and the reason the refusal in `core/Teach` can fire at all.
    void open(Gtk::Window& parent, const core::Roster& roster,
              const core::PageRules& rules, const std::string& broker_id,
              const core::PageNeedles& needles, const std::string& today);

    // Emitted with the rule to keep. The dialog never writes a file -- the
    // Shell owns the path, the pump and the repaint, the same seam the other
    // three windows use.
    sigc::signal<void(core::PageRule)>& signal_taught() { return m_taught; }

private:
    void build();
    void bind();

    void on_capture();               // take the pasted text as the current page
    void on_forget();                // drop the current page
    void on_assign(core::Bucket b);  // put the selection in one of the three lists
    void on_save();
    void on_hidden();

    void refresh();                  // preview, buttons, the sentence under it
    void rebuild_page_view();        // show the captured page, or an empty box
    void rebuild_lists();
    void rebuild_suggestions();

    core::Sample which_sample() const;
    // What the user has picked out: the selection in the page view, or the
    // highlighted suggestion when there is no selection. One phrase, two
    // sources, so the three assign buttons have one code path.
    std::string chosen_phrase() const;
    const core::Broker* chosen_broker() const;
    void select_broker(const std::string& id);

    // One of the three marker lists. A struct rather than nine loose members,
    // for `Shell::TermBox`'s reason: three things that behave identically
    // should be BUILT identically, and the next list this window grows should
    // cost one line.
    struct MarkerList {
        widgets::Label          caption;
        widgets::Label          hint;
        widgets::ScrolledWindow scroll;
        widgets::ListBox        list;
        explicit MarkerList(const std::string& id)
            : caption(id + ".caption"), hint(id + ".hint"),
              scroll(id + ".scroll"), list(id + ".list") {}
        void build(const std::string& label, const std::string& explain);
    };

    widgets::Box   m_root, m_top, m_columns, m_left, m_right;
    widgets::Box   m_capture_row, m_assign_row, m_buttons;
    widgets::Label m_lede, m_broker_label, m_which_label, m_capture_hint,
                   m_sug_label, m_assign_label;
    widgets::DropDown m_broker, m_which;
    widgets::ScrolledWindow m_page_scroll, m_sug_scroll, m_right_scroll;
    widgets::TextView m_page_view;
    widgets::ListBox  m_sug_list;
    widgets::Button   m_capture, m_forget, m_as_site, m_as_here, m_as_gone;
    widgets::CheckButton m_needs_needle;
    // The two lines the app WORKED OUT rather than printed, so both are
    // `Reported` and therefore copyable -- s16's rule, landing in the window
    // where a maintainer is most likely to want to paste a result somewhere.
    widgets::Reported m_verdict;   // what the rule does to the captured pages
    widgets::Reported m_said;      // what the last click was told
    widgets::Button   m_cancel, m_save;

    MarkerList m_site, m_here, m_gone;

    Glib::RefPtr<Gtk::StringList> m_broker_names;
    Glib::RefPtr<Gtk::StringList> m_which_names;
    std::vector<std::string>      m_broker_ids;

    // The draft, and everything sensitive in this window. Cleared on hide.
    core::TeachDraft m_draft;
    core::Roster     m_roster;
    core::PageRules  m_rules;
    std::string      m_today;

    // Parallel to the suggestion rows: what each one says and where it thinks
    // it belongs, so activating a row can file it without re-deriving anything.
    std::vector<core::Suggestion> m_suggestions;

    bool m_setting = false;   // guards programmatic selection

    sigc::signal<void(core::PageRule)> m_taught;
};

}  // namespace delr
