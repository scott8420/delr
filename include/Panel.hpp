#pragma once
#include "core/Guide.hpp"
#include "widgets/Widgets.hpp"

#include <gtkmm/box.h>

// ─────────────────────────────────────────────────────────────────────────────
// Panel -- the helpful-info region on the right.
//
// Renders one `core::Guide` leaf and holds no other state. It reads no file,
// touches no case, and takes nothing but a `core::Topic` -- which is the same
// property `guide_for` has, carried up one layer so it survives contact with a
// window. See core/Guide.hpp for why that line is drawn where it is.
//
// TWO KINDS OF SHOWING, AND THE DIFFERENCE IS THE POINT
// -----------------------------------------------------
// `show_topic` is what the PAGE is. It persists.
// `peek` is what the pointer is on. It is transient, and `unpeek` returns to
// whatever `show_topic` last said.
//
// The peek is the whole reason this exists as a widget rather than as four
// static blurbs. s20's second ask was "hints on buttons", and this codebase
// already had tooltips on all five of them -- Scott did not see them, which is
// the finding. A tooltip is a 400ms hover gamble on text that took a paragraph
// to get right, it vanishes when you move to read it, and it cannot be
// selected or copied. The paragraph was the part worth writing; the panel is
// where a paragraph can be read.
//
// The tooltips stay. They are the short form, and they are what a user who
// has closed the panel still gets.
//
// WHY IT SCROLLS AND THE PAGE DOES NOT
// ------------------------------------
// A scrollbar here is an admission that a leaf grew past its budget, and it is
// deliberately the cheapest possible failure: prose that overruns scrolls out
// of the way instead of pushing the buttons off the bottom of the window,
// which is exactly what has been happening to the pages for five sessions.
// The panel is where text is ALLOWED to be long, which is why the pages can
// stop being.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr {

class Panel : public widgets::Box {
public:
    Panel();

    void build();

    // The page's own leaf. Sticky: survives every peek and is what an unpeek
    // returns to.
    void show_topic(core::Topic t);

    // The leaf for the thing under the pointer or the keyboard focus.
    void peek(core::Topic t);

    // Back to the page's leaf. Safe to call when nothing was peeked.
    void unpeek();

    // Wires a widget so that entering it peeks and leaving it unpeeks. Takes a
    // plain `Gtk::Widget&` on purpose -- the panel does not care whether the
    // thing is a button, and a future row of anything gets this for free.
    //
    // Attaches an event controller and keeps no pointer to the widget. The
    // controller's lifetime is the widget's, so nothing here outlives what it
    // is watching.
    void attach(Gtk::Widget& w, core::Topic t);

    // The chart button, for the Shell to wire. The panel knows what it says;
    // what it opens is not the panel's business.
    widgets::Button& shape_button() { return m_shape_button; }

private:
    void render(const core::Guide& g);
    void clear_steps();

    widgets::ScrolledWindow m_scroll;
    widgets::Box            m_column;

    // The chart button. Lives at the TOP of the panel rather than the bottom
    // because it answers the question a lost user asks first, and a lost user
    // does not scroll.
    widgets::Button         m_shape_button;
    widgets::Separator      m_shape_rule;

    widgets::Label          m_title;
    widgets::Label          m_body;
    widgets::Box            m_steps;
    widgets::Label          m_caution;

    // What the page said, kept so an unpeek has somewhere to return to.
    core::Topic m_resting = core::Topic::Roster;
};

}  // namespace delr
