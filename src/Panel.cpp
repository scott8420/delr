#include "Panel.hpp"

#include <glibmm/markup.h>
#include <gtkmm/eventcontrollerfocus.h>
#include <gtkmm/eventcontrollermotion.h>

namespace delr {

namespace {

// Authored text, so nothing here can carry a user's data -- but it is escaped
// anyway, because the day somebody widens `Guide` to hold a broker name is the
// day an unescaped `&` becomes a rendering bug nobody can reproduce. The
// escape costs nothing and removes the question.
std::string esc(const std::string& s) { return Glib::Markup::escape_text(s); }

}  // namespace

Panel::Panel()
    : widgets::Box("panel", Gtk::Orientation::VERTICAL, 0),
      m_scroll("panel.scroll"),
      m_column("panel.column", Gtk::Orientation::VERTICAL, 12),
      m_shape_button("panel.shape"),
      m_shape_rule("panel.shape.rule"),
      m_title("panel.title"),
      m_body("panel.body"),
      m_steps("panel.steps", Gtk::Orientation::VERTICAL, 6),
      m_caution("panel.caution") {}

void Panel::build() {
    set_size_request(300, -1);

    // The chart button. Its handler is set by the Shell -- the panel knows
    // what it says, not what it opens, same seam as everywhere else.
    m_shape_button.set_label("How delr works");
    m_shape_button.set_tooltip_text(
        "The whole shape: what you do, and what delr does");
    m_shape_button.set_margin_top(12);
    m_shape_button.set_margin_start(12);
    m_shape_button.set_margin_end(12);

    m_shape_rule.set_margin_top(6);

    for (widgets::Label* l : {&m_title, &m_body, &m_caution}) {
        l->set_wrap(true);
        l->set_xalign(0.0f);
        l->set_margin_start(12);
        l->set_margin_end(12);
        // A wrapping label still reports its UNWRAPPED width as its natural
        // one, so without this the panel's natural width is the longest
        // paragraph in `core::Guide` -- and the first screenshot showed it
        // taking ~400px on a wide window while `set_size_request` politely
        // asked for 300. The width it took came out of the case list, which
        // was clipping at the time.
        //
        // Same root cause as the clipped rows on the cases page: the split did
        // not create these, it removed the slack that was hiding them.
        l->set_max_width_chars(1);
        l->set_hexpand(true);
    }
    m_title.set_margin_top(12);
    m_caution.set_margin_bottom(12);

    m_steps.set_margin_start(12);
    m_steps.set_margin_end(12);

    m_column.append(m_title);
    m_column.append(m_body);
    m_column.append(m_steps);
    m_column.append(m_caution);

    m_scroll.set_child(m_column);
    m_scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_scroll.set_vexpand(true);

    append(m_shape_button);
    append(m_shape_rule);
    append(m_scroll);

    show_topic(core::Topic::Roster);
}

void Panel::clear_steps() {
    while (Gtk::Widget* c = m_steps.get_first_child()) m_steps.remove(*c);
}

void Panel::render(const core::Guide& g) {
    m_title.set_markup("<b>" + esc(g.title) + "</b>");
    m_body.set_text(g.body);

    clear_steps();
    // Numbered HERE and not in the table: the surface decides nothing,
    // including where the digits go. A step list that arrived pre-numbered
    // could not be reordered without editing prose.
    int n = 1;
    for (const std::string& s : g.steps) {
        // Per-row and transient, so named for the Inspector but kept out of
        // the registry -- these are rebuilt on every topic change and would
        // otherwise churn it.
        auto* row = Gtk::make_managed<widgets::Label>(
            widgets::unregistered, "panel.step");
        row->set_markup("<b>" + std::to_string(n++) + ".</b>  " + esc(s));
        row->set_wrap(true);
        row->set_xalign(0.0f);
        row->set_max_width_chars(1);
        row->set_hexpand(true);
        m_steps.append(*row);
    }
    m_steps.set_visible(!g.steps.empty());

    // Dimmed rather than coloured. A caution here is not an error -- it is the
    // sentence the user's intuition gets wrong -- and rendering it in warning
    // red would make eleven ordinary explanations look like eleven problems.
    m_caution.set_markup("<i>" + esc(g.caution) + "</i>");
    m_caution.set_visible(!g.caution.empty());
    m_caution.add_css_class("dim-label");
}

void Panel::show_topic(core::Topic t) {
    m_resting = t;
    render(core::guide_for(t));
}

void Panel::peek(core::Topic t) { render(core::guide_for(t)); }

void Panel::unpeek() { render(core::guide_for(m_resting)); }

void Panel::attach(Gtk::Widget& w, core::Topic t) {
    // Pointer.
    auto motion = Gtk::EventControllerMotion::create();
    motion->signal_enter().connect(
        [this, t](double, double) { peek(t); });
    motion->signal_leave().connect([this]() { unpeek(); });
    w.add_controller(motion);

    // Keyboard, and not an afterthought: a user tabbing through the cases row
    // is exactly the user who cannot see a tooltip, since tooltips are a
    // pointer affordance and do not fire on focus. Without this the panel
    // would be a hint system that only works for people using a mouse.
    auto focus = Gtk::EventControllerFocus::create();
    focus->signal_enter().connect([this, t]() { peek(t); });
    focus->signal_leave().connect([this]() { unpeek(); });
    w.add_controller(focus);
}

}  // namespace delr
