#pragma once
#include "widgets/Widgets.hpp"
#include "core/Broker.hpp"
#include "core/Case.hpp"
#include "core/Statute.hpp"

#include <gtkmm/window.h>

#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// ReplyDialog -- the other end of the letter.
//
// ── The window with no evidence in it ───────────────────────────────────────
//
// Every other window in this program is arranged around something delr
// observed: a page it fetched, a tunnel it probed, a rule it ran. This one is
// arranged around something a person read in their own mail and is now telling
// the app about. delr does not hold a mail password, cannot see the reply, and
// has no way to check that one arrived -- which is the same standing
// ComposeDialog's "I sent this" has, and it is recorded the same way: as a
// dated claim by a human, never as an observation.
//
// So the window is deliberately small and asks exactly one question. There is
// no box to paste the letter into, and there is not going to be one. A reply
// from a data broker is addressed to the user by name, usually quotes the
// listing back, and frequently carries a case reference tied to their identity;
// `core/Journal`'s header already refuses free text for exactly this reason,
// and a text box here would be a back door to the rule rather than an
// exception to it. What the file needs is the DATE and the ANSWER, which are
// what a statutory complaint runs on and what a user's own sent-mail folder is
// bad at proving to a third party.
//
// ── The dialog decides nothing ──────────────────────────────────────────────
//
// Same rule as the other four. What an answer does to the case is
// `core::apply_replied`; what it does to the clock is `core::chase_for`; the
// deadline arithmetic is `core::statute_due_extended`. This file offers six
// radio buttons and one sentence about what pressing Record will mean.
//
// ── That sentence is the point ──────────────────────────────────────────────
//
// s18's teaching window put the acceptance test in front of the person making
// the artefact, and this is the same move in miniature: the window does not say
// "you picked Confirmed", it says WHAT CONFIRMED WILL DO -- that it will not
// mark the listing removed, and that it will put a check on the case today. The
// consequences here are not guessable from the labels, and two of them are the
// exact places a user's intuition is wrong:
//
//   Confirmed    -- reads like "done", and is the one answer the whole program
//                   exists to distrust. The window says so before the click.
//   Verification -- reads like a brush-off, and usually is not one. The window
//                   says whose move it is.
//
// ── Lifetime: hide on close, and hiding CLEARS ──────────────────────────────
//
// The Cairn pattern, fifth instance. It holds less than any of the others -- a
// case id, a broker name, a statute row -- and it clears anyway, because the
// exception is what people copy.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr {

class ReplyDialog : public Gtk::Window {
public:
    ReplyDialog();
    ~ReplyDialog() override;

    // Snapshots, for the reason the other four take them: the Shell's tables
    // can be reloaded from the menu while this is up. `law` may be null and
    // usually is, which is the `Untimed` path -- the window then says there is
    // no deadline rather than printing one it made up.
    void open(Gtk::Window& parent, const core::Broker& b, const core::Case& k,
              const core::Statute* law, const std::string& today);

    // The user's claim about their own mail: which case, what was said, on what
    // ground. The Shell owns the caseload, the journal and the repaint.
    sigc::signal<void(std::string, core::Answer, core::Refusal)>& signal_replied() {
        return m_replied;
    }

private:
    void build();
    void bind();
    void restate();          // repaint the consequence sentence
    void on_record();
    void on_hidden();

    core::Answer  chosen_answer() const;
    core::Refusal chosen_ground() const;

    widgets::Box   m_root, m_ground_box, m_buttons;
    widgets::Label m_prompt, m_answer_label, m_ground_label, m_no_paste;
    // What the app WORKED OUT rather than printed, so it is copyable -- s16's
    // rule. Both of these are derived: one from the statute table, one from
    // what `apply_replied` is about to do.
    widgets::Reported m_standing, m_consequence;

    widgets::CheckButton m_ack, m_ext, m_ver, m_con, m_ref;
    widgets::CheckButton m_g_exempt, m_g_norecord, m_g_unverified, m_g_denied;

    widgets::Button m_close, m_record;

    core::Case    m_case;      // snapshots, cleared on hide
    core::Broker  m_broker;
    core::Statute m_law;
    bool          m_has_law = false;
    std::string   m_today;
    std::string   m_filed_on;  // the case's copy; the Shell holds the anchor

    sigc::signal<void(std::string, core::Answer, core::Refusal)> m_replied;
};

}  // namespace delr
