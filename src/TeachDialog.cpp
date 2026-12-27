// TeachDialog -- captures two pages and arranges labels around core/Teach. No
// judgments here; see the header.
#include "TeachDialog.hpp"
#include "Log.hpp"

#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/listboxrow.h>

namespace delr {
namespace {

// The user's words for the three lists. The core's names (`fingerprint`,
// `present`, `absent`) are the file's vocabulary and the right one for a rule
// somebody reads in an editor; they are the wrong one for a person who has
// never seen the file.
const char* kSiteLabel = "The site itself";
const char* kHereLabel = "The record is there";
const char* kGoneLabel = "The record is gone";

}  // namespace

void TeachDialog::MarkerList::build(const std::string& label,
                                    const std::string& explain) {
    caption.set_markup("<b>" + label + "</b>");
    caption.set_xalign(0.0f);
    hint.set_text(explain);
    hint.set_wrap(true);
    hint.set_xalign(0.0f);
    hint.add_css_class("dim-label");
    list.set_selection_mode(Gtk::SelectionMode::NONE);
    scroll.set_child(list);
    scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    scroll.set_min_content_height(70);
    scroll.set_has_frame(true);
}

TeachDialog::TeachDialog()
    : m_root("teach.root", Gtk::Orientation::VERTICAL, 8),
      m_top("teach.top", Gtk::Orientation::HORIZONTAL, 8),
      m_columns("teach.columns", Gtk::Orientation::HORIZONTAL, 16),
      m_left("teach.left", Gtk::Orientation::VERTICAL, 6),
      m_right("teach.right", Gtk::Orientation::VERTICAL, 10),
      m_capture_row("teach.capture.row", Gtk::Orientation::HORIZONTAL, 8),
      m_assign_row("teach.assign.row", Gtk::Orientation::HORIZONTAL, 6),
      m_buttons("teach.buttons", Gtk::Orientation::HORIZONTAL, 8),
      m_lede("teach.lede"),
      m_broker_label("teach.broker.label"),
      m_which_label("teach.which.label"),
      m_capture_hint("teach.capture.hint"),
      m_sug_label("teach.suggestions.label"),
      m_assign_label("teach.assign.label"),
      m_broker("teach.broker"),
      m_which("teach.which"),
      m_page_scroll("teach.page.scroll"),
      m_sug_scroll("teach.suggestions.scroll"),
      m_right_scroll("teach.right.scroll"),
      m_page_view("teach.page.view"),
      m_sug_list("teach.suggestions.list"),
      m_capture("teach.capture", "Capture this page"),
      m_forget("teach.forget", "Forget it"),
      m_as_site("teach.assign.site", kSiteLabel),
      m_as_here("teach.assign.here", kHereLabel),
      m_as_gone("teach.assign.gone", kGoneLabel),
      m_needs_needle("teach.needs_needle",
                     "This broker's listing pages are about one person"),
      m_verdict("teach.verdict"),
      m_said("teach.said"),
      m_cancel("teach.cancel", "Cancel"),
      m_save("teach.save", "Save rule"),
      m_site("teach.site"), m_here("teach.here"), m_gone("teach.gone") {
    set_name("teach");
    build();
    bind();
}

TeachDialog::~TeachDialog() = default;

void TeachDialog::build() {
    set_title("Teach delr to read a broker's page");
    set_default_size(960, 720);
    set_modal(true);
    set_hide_on_close(true);   // and hiding CLEARS -- see the header

    m_root.set_margin(16);

    m_lede.set_text(
        "delr can only tell that a listing has come down if it knows what this "
        "broker's page says when it has, and what it says when it hasn't. Show "
        "it both. Open the page in your own browser, select all, copy, and "
        "paste it below — that costs the broker nothing and works on the sites "
        "that refuse us any other way.");
    m_lede.set_wrap(true);
    m_lede.set_xalign(0.0f);
    m_lede.add_css_class("dim-label");

    m_broker_label.set_text("Broker");
    m_broker.set_hexpand(true);
    m_broker_names = Gtk::StringList::create({});
    m_broker.set_model(m_broker_names);
    m_top.append(m_broker_label);
    m_top.append(m_broker);

    // ── left: the page ───────────────────────────────────────────────────────
    m_which_label.set_text("This page is one where…");
    m_which_label.set_xalign(0.0f);
    m_which_names = Gtk::StringList::create(
        {"…my record IS on it", "…the broker says there is NOTHING"});
    m_which.set_model(m_which_names);
    m_which.set_selected(0);

    m_capture_hint.set_wrap(true);
    m_capture_hint.set_xalign(0.0f);
    m_capture_hint.add_css_class("dim-label");

    m_page_view.set_wrap_mode(Gtk::WrapMode::WORD_CHAR);
    m_page_view.set_monospace(false);
    m_page_scroll.set_child(m_page_view);
    m_page_scroll.set_policy(Gtk::PolicyType::AUTOMATIC, Gtk::PolicyType::AUTOMATIC);
    m_page_scroll.set_has_frame(true);
    m_page_scroll.set_vexpand(true);
    m_page_scroll.set_min_content_height(200);

    m_capture_row.append(m_capture);
    m_capture_row.append(m_forget);

    m_assign_label.set_text(
        "Select a phrase above — or pick one below — then say what it means:");
    m_assign_label.set_wrap(true);
    m_assign_label.set_xalign(0.0f);
    m_assign_row.append(m_as_site);
    m_assign_row.append(m_as_here);
    m_assign_row.append(m_as_gone);

    m_sug_label.set_text("Phrases worth considering");
    m_sug_label.set_xalign(0.0f);
    m_sug_list.set_selection_mode(Gtk::SelectionMode::SINGLE);
    m_sug_scroll.set_child(m_sug_list);
    m_sug_scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_sug_scroll.set_has_frame(true);
    m_sug_scroll.set_min_content_height(150);

    m_left.set_hexpand(true);
    m_left.append(m_which_label);
    m_left.append(m_which);
    m_left.append(m_capture_hint);
    m_left.append(m_page_scroll);
    m_left.append(m_capture_row);
    m_left.append(m_assign_label);
    m_left.append(m_assign_row);
    m_left.append(m_sug_label);
    m_left.append(m_sug_scroll);

    // ── right: the rule ──────────────────────────────────────────────────────
    m_site.build(kSiteLabel, core::bucket_text(core::Bucket::Fingerprint));
    m_here.build(kHereLabel, core::bucket_text(core::Bucket::Present));
    m_gone.build(kGoneLabel, core::bucket_text(core::Bucket::Absent));

    m_needs_needle.set_tooltip_text(
        "Tick this when the broker's listing pages are per-person rather than "
        "one page per search. delr will then also require your own details to "
        "be on the page before it calls a listing present — which is what lets "
        "their disappearance count as a removal.");

    for (MarkerList* m : {&m_site, &m_here, &m_gone}) {
        m_right.append(m->caption);
        m_right.append(m->hint);
        m_right.append(m->scroll);
    }
    m_right.append(m_needs_needle);
    m_right_scroll.set_child(m_right);
    m_right_scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_right_scroll.set_hexpand(true);
    m_right_scroll.set_vexpand(true);

    m_columns.append(m_left);
    m_columns.append(m_right_scroll);
    m_columns.set_vexpand(true);

    m_save.add_css_class("suggested-action");
    m_save.set_sensitive(false);
    m_buttons.set_halign(Gtk::Align::END);
    m_buttons.append(m_cancel);
    m_buttons.append(m_save);

    m_root.append(m_lede);
    m_root.append(m_top);
    m_root.append(m_columns);
    m_root.append(m_verdict);
    m_root.append(m_said);
    m_root.append(m_buttons);
    set_child(m_root);
}

void TeachDialog::bind() {
    m_broker.property_selected().signal_changed().connect([this] {
        if (m_setting) return;
        // Switching brokers mid-draft would silently attach markers read off
        // one company's page to another company's rule. The pages stay -- they
        // are what is on screen -- and the rule starts again from whatever
        // that broker already has.
        const core::Broker* b = chosen_broker();
        const std::string id = b ? b->id : std::string();
        core::TeachDraft fresh;
        if (const core::PageRule* p = core::rules_find(m_rules, id))
            fresh = core::teach_from_rule(*p);
        fresh.broker_id = id;
        fresh.needles   = m_draft.needles;
        fresh.listing   = m_draft.listing;
        fresh.gone      = m_draft.gone;
        m_draft = fresh;
        m_needs_needle.set_active(m_draft.needs_needle);
        m_said.set_text("");
        rebuild_lists();
        rebuild_suggestions();
        refresh();
    });

    m_which.property_selected().signal_changed().connect([this] {
        if (m_setting) return;
        rebuild_page_view();
        refresh();
    });

    m_capture.signal_clicked().connect(sigc::mem_fun(*this, &TeachDialog::on_capture));
    m_forget.signal_clicked().connect(sigc::mem_fun(*this, &TeachDialog::on_forget));

    m_as_site.signal_clicked().connect(
        [this] { on_assign(core::Bucket::Fingerprint); });
    m_as_here.signal_clicked().connect(
        [this] { on_assign(core::Bucket::Present); });
    m_as_gone.signal_clicked().connect(
        [this] { on_assign(core::Bucket::Absent); });

    // Double-clicking a suggestion files it where the module thinks it goes.
    // The three buttons stay: the suggestion is a proposal, and overruling it
    // has to be as easy as accepting it.
    m_sug_list.signal_row_activated().connect([this](Gtk::ListBoxRow* row) {
        if (!row) return;
        const int i = row->get_index();
        if (i < 0 || static_cast<std::size_t>(i) >= m_suggestions.size()) return;
        on_assign(m_suggestions[static_cast<std::size_t>(i)].suggests);
    });

    m_needs_needle.signal_toggled().connect([this] {
        m_draft.needs_needle = m_needs_needle.get_active();
        refresh();
    });

    m_cancel.signal_clicked().connect([this] { set_visible(false); });
    m_save.signal_clicked().connect(sigc::mem_fun(*this, &TeachDialog::on_save));
    signal_hide().connect(sigc::mem_fun(*this, &TeachDialog::on_hidden));

    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect(
        [this](guint keyval, guint, Gdk::ModifierType) {
            if (keyval == GDK_KEY_Escape) { set_visible(false); return true; }
            return false;
        }, false);
    add_controller(keys);
}

void TeachDialog::open(Gtk::Window& parent, const core::Roster& roster,
                       const core::PageRules& rules, const std::string& broker_id,
                       const core::PageNeedles& needles, const std::string& today) {
    m_roster = roster;
    m_rules  = rules;
    m_today  = today;

    m_broker_ids.clear();
    std::vector<Glib::ustring> names;
    for (const auto& b : m_roster) {
        m_broker_ids.push_back(b.id);
        names.push_back(b.name.empty() ? b.id : b.name);
    }
    m_broker_names = Gtk::StringList::create(names);
    m_setting = true;
    m_broker.set_model(m_broker_names);
    m_broker.set_selected(GTK_INVALID_LIST_POSITION);
    m_which.set_selected(0);
    m_setting = false;

    // Start from the rule that is already there, if there is one. Re-teaching
    // a rotted rule is the common case after the first run of a broker, and
    // making somebody retype three working markers to fix a fourth is how a
    // maintenance tool stops being used.
    m_draft = core::TeachDraft{};
    if (const core::PageRule* p = core::rules_find(m_rules, broker_id))
        m_draft = core::teach_from_rule(*p);
    m_draft.broker_id = broker_id;
    // The user's own terms. PII, and the whole reason the refusal in
    // core/Teach can fire; gone again the moment this window hides.
    m_draft.needles = needles;

    select_broker(broker_id);
    m_needs_needle.set_active(m_draft.needs_needle);
    m_said.set_text("");

    rebuild_page_view();
    rebuild_lists();
    rebuild_suggestions();
    refresh();

    set_transient_for(parent);
    present();
    m_page_view.grab_focus();
}

core::Sample TeachDialog::which_sample() const {
    return m_which.get_selected() == 1 ? core::Sample::Gone : core::Sample::Listing;
}

const core::Broker* TeachDialog::chosen_broker() const {
    const guint sel = m_broker.get_selected();
    if (sel == GTK_INVALID_LIST_POSITION || sel >= m_broker_ids.size()) return nullptr;
    return core::roster_find(m_roster, m_broker_ids[sel]);
}

void TeachDialog::select_broker(const std::string& id) {
    for (std::size_t i = 0; i < m_broker_ids.size(); ++i) {
        if (m_broker_ids[i] != id) continue;
        if (m_broker.get_selected() == i) return;
        m_setting = true;
        m_broker.set_selected(static_cast<guint>(i));
        m_setting = false;
        return;
    }
}

// ── The page ─────────────────────────────────────────────────────────────────
// Captured, the box shows the NORMALISED text and is read-only. That is not
// tidiness: a selection has to be a string the matcher will actually find, and
// what the matcher sees is `page_text` of the body. Showing raw HTML and then
// quietly normalising a selection out of it would mean the phrase somebody
// picked and the phrase the rule got were two different things -- which is the
// exact class of surprise this window exists to remove.
void TeachDialog::rebuild_page_view() {
    const core::PageSample& s = core::teach_sample(m_draft, which_sample());
    auto buf = m_page_view.get_buffer();
    if (s.have()) {
        buf->set_text(s.text);
        m_page_view.set_editable(false);
        m_capture_hint.set_text(
            "Captured, and shown the way delr reads it — lower case, markup "
            "stripped. Select any phrase and file it on the right.");
    } else {
        buf->set_text("");
        m_page_view.set_editable(true);
        m_capture_hint.set_text(
            which_sample() == core::Sample::Listing
                ? "Paste a page where your record IS listed, then press Capture."
                : "Paste a page where the broker says it has nothing — search "
                  "them for a name nobody has, or come back after a removal. "
                  "This is the half that decides a listing has come down, and "
                  "it cannot be read off your own live listing.");
    }
}

void TeachDialog::on_capture() {
    auto buf = m_page_view.get_buffer();
    const std::string raw = std::string(buf->get_text());
    if (raw.empty()) {
        m_said.set_text("There is nothing in the box to capture.");
        return;
    }
    core::teach_set_sample(m_draft, which_sample(), raw);
    if (!core::teach_sample(m_draft, which_sample()).have()) {
        m_said.set_text(
            "Nothing readable came out of that — no text left once the markup "
            "was stripped.");
        return;
    }
    // COUNTS, never content. This is a broker's page about the user; the log
    // gets its size and nothing else.
    if (auto lg = log::get(log::Area::Cases))
        lg->info("teach: captured {} page, {} bytes",
                 core::sample_name(which_sample()), raw.size());
    m_said.set_text("");
    rebuild_page_view();
    rebuild_suggestions();
    refresh();
}

void TeachDialog::on_forget() {
    core::teach_set_sample(m_draft, which_sample(), "");
    m_said.set_text("");
    rebuild_page_view();
    rebuild_suggestions();
    refresh();
}

std::string TeachDialog::chosen_phrase() const {
    Gtk::TextBuffer::const_iterator a, b;
    if (m_page_view.get_buffer()->get_selection_bounds(a, b))
        return std::string(m_page_view.get_buffer()->get_text(a, b));
    if (auto* row = m_sug_list.get_selected_row()) {
        const int i = row->get_index();
        if (i >= 0 && static_cast<std::size_t>(i) < m_suggestions.size())
            return m_suggestions[static_cast<std::size_t>(i)].text;
    }
    return {};
}

// ── Filing a phrase ──────────────────────────────────────────────────────────
// Every judgment below is `teach_add`'s. This function's whole job is to ask
// once and print the answer -- asking twice (check, then add) is how a window
// ends up validating one thing and storing another.
void TeachDialog::on_assign(core::Bucket b) {
    const std::string phrase = chosen_phrase();
    if (phrase.empty()) {
        m_said.set_text(
            "Select some text in the page above, or pick one of the suggestions.");
        return;
    }
    const core::MarkerProblem p = core::teach_add(m_draft, b, phrase);
    m_said.set_text(core::marker_problem_text(p));
    if (core::marker_problem_blocking(p)) return;

    rebuild_lists();
    rebuild_suggestions();
    refresh();
}

void TeachDialog::rebuild_lists() {
    const std::pair<MarkerList*, core::Bucket> lists[] = {
        {&m_site, core::Bucket::Fingerprint},
        {&m_here, core::Bucket::Present},
        {&m_gone, core::Bucket::Absent},
    };
    for (const auto& [ui, bucket] : lists) {
        while (auto* row = ui->list.get_row_at_index(0)) ui->list.remove(*row);
        for (const std::string& m : core::teach_list(m_draft, bucket)) {
            // Transient per-row content: named for the Inspector, NOT
            // registered -- these come and go on every click.
            auto* row = Gtk::make_managed<widgets::Box>(
                widgets::unregistered, "teach.marker.row",
                Gtk::Orientation::HORIZONTAL, 8);
            auto* lab = Gtk::make_managed<widgets::Label>(
                widgets::unregistered, "teach.marker.text", m);
            lab->set_xalign(0.0f);
            lab->set_wrap(true);
            lab->set_hexpand(true);
            lab->set_selectable(true);
            auto* del = Gtk::make_managed<widgets::Button>(
                widgets::unregistered, "teach.marker.remove", "Remove");
            del->add_css_class("flat");
            const std::string copy = m;
            const core::Bucket which = bucket;
            del->signal_clicked().connect([this, copy, which] {
                core::teach_remove(m_draft, which, copy);
                m_said.set_text("");
                rebuild_lists();
                rebuild_suggestions();
                refresh();
            });
            row->append(*lab);
            row->append(*del);
            row->set_margin(4);
            ui->list.append(*row);
        }
    }
}

void TeachDialog::rebuild_suggestions() {
    while (auto* row = m_sug_list.get_row_at_index(0)) m_sug_list.remove(*row);
    m_suggestions = core::teach_suggestions(m_draft);

    if (m_suggestions.empty()) {
        auto* lab = Gtk::make_managed<widgets::Label>(
            widgets::unregistered, "teach.suggestion.none",
            core::teach_sample(m_draft, core::Sample::Listing).have() ||
                    core::teach_sample(m_draft, core::Sample::Gone).have()
                ? "Nothing left to suggest — pick phrases out of the page above."
                : "Capture a page and delr will propose some phrases.");
        lab->set_xalign(0.0f);
        lab->set_wrap(true);
        lab->add_css_class("dim-label");
        lab->set_margin(6);
        m_sug_list.append(*lab);
        return;
    }

    for (const core::Suggestion& s : m_suggestions) {
        // The tag is the point of the list: it is the module telling the user
        // which of the three questions this phrase answers, which is the thing
        // nobody can work out with one page open.
        const char* tag = s.suggests == core::Bucket::Absent      ? "gone"
                          : s.suggests == core::Bucket::Present   ? "there"
                                                                  : "site";
        auto* lab = Gtk::make_managed<widgets::Label>(
            widgets::unregistered, "teach.suggestion.row",
            std::string("[") + tag + "]  " + s.text);
        lab->set_xalign(0.0f);
        lab->set_wrap(true);
        lab->set_margin(4);
        m_sug_list.append(*lab);
    }
}

// ── The sentence the window exists for ───────────────────────────────────────
// The rule is RUN, here, against the pages on screen, every time anything
// changes. Not "you have three markers" -- what those three markers do to
// these two pages.
void TeachDialog::refresh() {
    const core::TeachPreview p = core::teach_preview(m_draft);

    std::string say = core::readiness_text(p.readiness);
    if (p.ran_listing || p.ran_gone) {
        say += "  (";
        if (p.ran_listing)
            say += std::string("listed page → ") + core::page_verdict_name(p.listing);
        if (p.ran_listing && p.ran_gone) say += "; ";
        if (p.ran_gone)
            say += std::string("empty page → ") + core::page_verdict_name(p.gone);
        say += ")";
    }
    for (const std::string& problem : p.problems) say += "  " + problem + ".";
    m_verdict.set_text(say);

    m_save.set_sensitive(core::readiness_savable(p.readiness));
    const bool captured = m_draft.listing.have() || m_draft.gone.have();
    m_as_site.set_sensitive(captured);
    m_as_here.set_sensitive(captured);
    m_as_gone.set_sensitive(captured);
    m_forget.set_sensitive(core::teach_sample(m_draft, which_sample()).have());
    m_capture.set_sensitive(!core::teach_sample(m_draft, which_sample()).have());
}

void TeachDialog::on_save() {
    const core::TeachPreview p = core::teach_preview(m_draft);
    if (!core::readiness_savable(p.readiness)) return;

    if (auto lg = log::get(log::Area::Cases))
        lg->info("{} -> {}", core::teach_log_ref(m_draft),
                 core::readiness_name(p.readiness));

    // `today` is the review date, and it is the one in this program that is
    // earned rather than typed: whoever is standing here has just read the
    // live page.
    m_taught.emit(core::teach_rule(m_draft, m_today));
    set_visible(false);   // clears, via on_hidden
}

// Hiding clears, and this window has the most to clear of any of them: two
// broker pages about the user, and the user's own needles beside them. See
// the header.
void TeachDialog::on_hidden() {
    core::teach_clear(m_draft);
    m_page_view.get_buffer()->set_text("");
    m_page_view.set_editable(true);
    m_verdict.set_text("");
    m_said.set_text("");
    m_save.set_sensitive(false);
    m_suggestions.clear();
    while (auto* row = m_sug_list.get_row_at_index(0)) m_sug_list.remove(*row);
    for (MarkerList* ui : {&m_site, &m_here, &m_gone})
        while (auto* row = ui->list.get_row_at_index(0)) ui->list.remove(*row);
    m_roster.clear();
    m_rules.clear();
    m_broker_ids.clear();
    m_setting = true;
    m_broker_names = Gtk::StringList::create({});
    m_broker.set_model(m_broker_names);
    m_which.set_selected(0);
    m_setting = false;
    m_needs_needle.set_active(false);
}

}  // namespace delr
