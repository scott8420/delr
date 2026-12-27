#include "AboutWindow.hpp"
#include "Registry.hpp"
#include "core/Notices.hpp"

#include <glibmm/markup.h>
#include <gtkmm/box.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/separator.h>

#include <curl/curlver.h>
#include <gtkmmconfig.h>
#include <spdlog/version.h>

namespace delr {

namespace {

std::string esc(const std::string& s) { return Glib::Markup::escape_text(s); }

// A notice, rendered. Kept as a helper because the shape has to be identical
// across all eight -- an attribution list where one entry is laid out
// differently reads as an afterthought, which is exactly what it must not be.
Gtk::Widget* notice_row(const core::Notice& n) {
    auto* box = Gtk::make_managed<widgets::Box>(
        widgets::unregistered, "about.notice", Gtk::Orientation::VERTICAL, 2);
    box->set_margin_bottom(14);

    auto* head = Gtk::make_managed<widgets::Label>(
        widgets::unregistered, "about.notice.head");
    head->set_xalign(0.0f);
    head->set_wrap(true);
    head->set_max_width_chars(1);
    head->set_hexpand(true);
    head->set_markup("<b>" + esc(n.name) + "</b>  <span size='small'>" +
                     esc(core::bond_name(n.bond)) + "</span>");
    box->append(*head);

    auto* body = Gtk::make_managed<widgets::Label>(
        widgets::unregistered, "about.notice.body");
    body->set_xalign(0.0f);
    body->set_wrap(true);
    body->set_max_width_chars(1);
    body->set_hexpand(true);
    body->set_markup(
        esc(n.note) + "\n<span size='small'>" + esc(n.license) + "  --  " +
        esc(n.copyright) + "\n" + esc(n.url) + "</span>");
    body->add_css_class("dim-label");
    // Selectable: a copyright line a user cannot copy is a notice that assumes
    // nobody will ever need to quote it.
    body->set_selectable(true);
    box->append(*body);

    return box;
}

}  // namespace

std::string AboutWindow::built_against() {
    // Reported rather than hardcoded. This program says elsewhere that a claim
    // without provenance asks to be believed on trust; a version string typed
    // into a source file is that same claim, and it goes stale the first time
    // somebody builds on a different machine.
    //
    // GTK is asked at RUN time and the rest at COMPILE time, which is the
    // honest distinction: GTK can be swapped underneath a built binary and the
    // headers cannot.
    std::string s;
    s += "GTK " + std::to_string(gtk_get_major_version()) + "." +
         std::to_string(gtk_get_minor_version()) + "." +
         std::to_string(gtk_get_micro_version());
    s += "   gtkmm " + std::to_string(GTKMM_MAJOR_VERSION) + "." +
         std::to_string(GTKMM_MINOR_VERSION) + "." +
         std::to_string(GTKMM_MICRO_VERSION);
    s += "\nlibcurl " LIBCURL_VERSION;
    s += "   spdlog " + std::to_string(SPDLOG_VER_MAJOR) + "." +
         std::to_string(SPDLOG_VER_MINOR) + "." +
         std::to_string(SPDLOG_VER_PATCH);
    s += "   json " + core::vendored_json_version();
    return s;
}

AboutWindow::AboutWindow(Gtk::Window& parent)
    : m_page(widgets::unregistered, "about.page", Gtk::Orientation::VERTICAL, 8) {
    set_name("about");
    registry::add("about", this);

    set_title("About delr");
    set_modal(true);
    set_default_size(460, 560);
    set_transient_for(parent);
    set_hide_on_close(true);

    auto* hb = Gtk::make_managed<Gtk::HeaderBar>();
    hb->set_show_title_buttons(true);
    set_titlebar(*hb);

    m_page.set_margin(24);

    // The mark, out of the compiled-in bundle. If this renders blank the
    // resource path join is wrong -- see resources/delr.gresource.xml, and
    // check with `gresource list build/delr` rather than by staring at it.
    auto* logo = Gtk::make_managed<widgets::Image>(
        widgets::unregistered, "about.logo");
    logo->set_from_icon_name("delr-logo-symbolic");
    logo->set_pixel_size(96);
    logo->set_margin_bottom(4);
    m_page.append(*logo);

    auto* name = Gtk::make_managed<widgets::Label>(
        widgets::unregistered, "about.name");
    name->set_markup("<span size='xx-large' weight='bold'>delr</span>");
    m_page.append(*name);

    auto* tagline = Gtk::make_managed<widgets::Label>(
        widgets::unregistered, "about.tagline");
    tagline->set_wrap(true);
    tagline->set_justify(Gtk::Justification::CENTER);
    tagline->set_max_width_chars(46);
    tagline->add_css_class("dim-label");
    tagline->set_text(
        "Get your personal data out of data brokers, and check that it stays "
        "out. Nothing here trusts a broker's word for it.");
    m_page.append(*tagline);

    auto* versions = Gtk::make_managed<widgets::Label>(
        widgets::unregistered, "about.versions");
    versions->set_justify(Gtk::Justification::CENTER);
    versions->set_selectable(true);
    versions->add_css_class("dim-label");
    versions->set_margin_top(8);
    versions->set_markup("<span size='small'>" + esc(built_against()) +
                         "</span>");
    m_page.append(*versions);

    auto* rule = Gtk::make_managed<widgets::Separator>(
        widgets::unregistered, "about.rule");
    rule->set_margin_top(12);
    rule->set_margin_bottom(8);
    m_page.append(*rule);

    auto* heading = Gtk::make_managed<widgets::Label>(
        widgets::unregistered, "about.notices.heading");
    heading->set_xalign(0.0f);
    heading->set_wrap(true);
    heading->set_max_width_chars(1);
    heading->set_hexpand(true);
    heading->set_markup(
        "<b>Built on other people's work</b>\n<span size='small'>"
        "What is in this binary, how it got here, and the notice each licence "
        "asks be carried. Also available as <tt>delr --notices</tt>."
        "</span>");
    m_page.append(*heading);

    auto* list = Gtk::make_managed<widgets::Box>(
        widgets::unregistered, "about.notices", Gtk::Orientation::VERTICAL, 0);
    list->set_margin_top(12);
    for (const core::Notice& n : core::notices()) list->append(*notice_row(n));

    auto* scroll = Gtk::make_managed<widgets::ScrolledWindow>(
        widgets::unregistered, "about.scroll");
    scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    scroll->set_vexpand(true);
    scroll->set_child(*list);
    m_page.append(*scroll);

    set_child(m_page);
}

AboutWindow::~AboutWindow() { registry::remove(this); }

}  // namespace delr
