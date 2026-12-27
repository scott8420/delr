#include "App.hpp"
#include "Shell.hpp"
#include "Appearance.hpp"
#include "Log.hpp"

#include <gdkmm/display.h>
#include <gtkmm/icontheme.h>

// The resource pipeline's build-side seam. The app mark ships in a compiled-in
// GResource bundle (resources/delr.gresource.xml -> delr-resources.c, generated
// by glib-compile-resources). Declared extern "C" because that generated source
// compiles as C, so its getter has C linkage and there is no generated header
// to include or keep in sync.
extern "C" GResource* delr_resources_get_resource(void);

namespace delr {

App::App() : Gtk::Application("org.delr.App") {}

Glib::RefPtr<App> App::create() {
    log::init();
    if (auto lg = log::get(log::Area::App)) lg->info("delr starting");
    return Glib::make_refptr_for_instance<App>(new App());
}

void App::on_activate() {
    // ── THE DESKTOP'S LIGHT/DARK PREFERENCE, BEFORE ANY WINDOW EXISTS ───────
    // GTK4 does not follow it on its own and delr does not link libadwaita, so
    // the app has to ask (see Appearance.hpp). Asking HERE, ahead of
    // `new Shell()`, is the difference between starting dark and starting
    // light and repainting -- a first frame in the wrong colour is a flash the
    // user sees every launch.
    //
    // Inside the first-activation block, NOT before it: follow_system()
    // subscribes to the portal's change signal, so calling it on a second
    // activation would stack a second subscription (and a second proxy) for no
    // gain. One call keeps following forever, which is the whole point of the
    // subscription.
    if (!m_shell) {
        appearance::follow_system();

        // The bundle, before any window can ask for an icon out of it.
        //
        // NB the path join: add_resource_path gets .../icons and GTK appends
        // scalable/apps/ itself. Mismatch it and set_icon_name returns a blank
        // image with NO error -- a concatenated path is a silent-failure
        // surface. Verify with `gresource list build/delr`, never by trusting
        // the build.
        g_resources_register(delr_resources_get_resource());
        if (auto display = Gdk::Display::get_default()) {
            auto icons = Gtk::IconTheme::get_for_display(display);
            icons->add_resource_path("/org/delr/App/icons");
        }

        m_shell = new Shell();
        add_window(*m_shell);
        m_shell->signal_hide().connect([this] { delete m_shell; m_shell = nullptr; });
        m_shell->build_ui();
    }
    m_shell->present();
}

}  // namespace delr
