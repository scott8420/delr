#pragma once
#include "widgets/Widgets.hpp"

#include <gtkmm/window.h>

// ─────────────────────────────────────────────────────────────────────────────
// AboutWindow -- what this program is, and whose work is in it.
//
// A custom `Gtk::Window` rather than `Gtk::AboutDialog`, and the reason matters
// because the usual one is wrong. `Gtk::AboutDialog` is NOT deprecated: GTK 4
// moved it off `GtkDialog` onto `GtkWindow` directly, so it escaped the 4.10
// sweep that took the chooser family. Cairn's own paradigm page says otherwise
// and should be corrected.
//
// The real reason is the content. `AboutDialog` takes ONE licence blob, and
// delr owes eight separate notices across three different kinds of obligation
// -- linked LGPL, vendored MIT, and shipped public-record data. Cramming that
// into a single scrolling field renders as a wall and loses the distinction the
// obligations actually turn on. `core/Notices` holds the structure; this window
// is what that structure looks like.
//
// LIFETIME: hide-on-close singleton, the Cairn shape. The Shell holds one,
// built lazily on first open and re-presented after; the X hides it. It never
// destructs mid-session, so its named children never re-register and there is
// no self-rebuild registry collision.
//
// A NOTE ON THE ONE RULE THIS WINDOW DOES NOT NEED: every other window in delr
// clears on hide, because every other window holds something about the person.
// This one holds nothing about anybody -- the same property `core::Guide` has,
// and for the same reason: its content comes from a pure table that takes no
// argument. It is the only surface here that is safe to screenshot.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr {

class AboutWindow : public Gtk::Window {
public:
    explicit AboutWindow(Gtk::Window& parent);
    ~AboutWindow() override;

private:
    // Versions are read HERE and not in `core/Notices`, and that is the seam
    // rather than an oversight: the core is GTK-free and cannot ask GTK what
    // version it is. The core holds what the licence requires -- which does not
    // change between machines -- and the window adds what this particular build
    // happens to be linked against.
    static std::string built_against();

    widgets::Box m_page;
};

}  // namespace delr
