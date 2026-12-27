// ReplyDialog -- six radios and one sentence about what pressing Record will
// mean. No judgments here; see the header.
#include "ReplyDialog.hpp"
#include "Log.hpp"

#include "core/Chase.hpp"

namespace delr {

ReplyDialog::ReplyDialog()
    : m_root("reply.root", Gtk::Orientation::VERTICAL, 8),
      m_ground_box("reply.ground.box", Gtk::Orientation::VERTICAL, 4),
      m_buttons("reply.buttons", Gtk::Orientation::HORIZONTAL, 8),
      m_prompt("reply.prompt"),
      m_answer_label("reply.answer.label"),
      m_ground_label("reply.ground.label"),
      m_no_paste("reply.nopaste"),
      m_standing("reply.standing"),
      m_consequence("reply.consequence"),
      m_ack("reply.a.ack", "They acknowledged it, and said nothing else"),
      m_ext("reply.a.ext", "They are taking the extra time the law allows"),
      m_ver("reply.a.ver", "They want you to prove who you are first"),
      m_con("reply.a.con", "They say they have removed the record"),
      m_ref("reply.a.ref", "They said no"),
      m_g_exempt("reply.g.exempt",
                 "The law does not reach this record (a consumer report, FCRA)"),
      m_g_norecord("reply.g.norecord", "They say they hold nothing about you"),
      m_g_unverified("reply.g.unverified",
                     "They say you did not prove who you are"),
      m_g_denied("reply.g.denied", "They refused and gave no ground you can answer"),
      m_close("reply.close", "Close"),
      m_record("reply.record", "Record this") {
    set_name("reply");
    build();
    bind();
}

ReplyDialog::~ReplyDialog() = default;

void ReplyDialog::build() {
    set_title("Record a reply");
    set_default_size(560, 520);
    set_modal(true);
    set_hide_on_close(true);

    m_root.set_margin(16);

    m_prompt.set_wrap(true);
    m_prompt.set_xalign(0.0f);
    m_prompt.add_css_class("dim-label");
    m_prompt.set_text(
        "delr cannot see your mail. This writes down that a reply came and what "
        "it said — dated, on your word, the same way \"I sent this\" is.");

    m_answer_label.set_xalign(0.0f);
    m_answer_label.set_wrap(true);
    m_answer_label.set_text("What did they say?");

    // Radios: one group, so exactly one answer can be recorded. GTK4 makes a
    // radio out of a CheckButton by grouping it; there is no separate type.
    m_ext.set_group(m_ack);
    m_ver.set_group(m_ack);
    m_con.set_group(m_ack);
    m_ref.set_group(m_ack);

    m_ground_label.set_xalign(0.0f);
    m_ground_label.set_wrap(true);
    m_ground_label.set_text("On what ground?");
    m_g_norecord.set_group(m_g_exempt);
    m_g_unverified.set_group(m_g_exempt);
    m_g_denied.set_group(m_g_exempt);

    m_ground_box.append(m_ground_label);
    m_ground_box.append(m_g_exempt);
    m_ground_box.append(m_g_norecord);
    m_ground_box.append(m_g_unverified);
    m_ground_box.append(m_g_denied);
    m_ground_box.set_margin_start(16);

    // The absence explained, exactly as ComposeDialog explains its missing Send
    // button. A gap where a text box should be teaches a user the feature is
    // half-built; a sentence teaches them what the program is.
    m_no_paste.set_xalign(0.0f);
    m_no_paste.set_wrap(true);
    m_no_paste.add_css_class("dim-label");
    m_no_paste.set_text(
        "There is nowhere to paste the letter itself, on purpose. Their reply "
        "has your name in it and delr's history file is the one thing here "
        "meant to be handed to somebody else. Keep the letter; delr keeps the "
        "date.");

    m_record.set_tooltip_text(
        "Write this down. It changes what delr expects next — read the line "
        "above the buttons.");

    m_buttons.set_halign(Gtk::Align::END);
    m_buttons.append(m_close);
    m_buttons.append(m_record);

    m_root.append(m_prompt);
    m_root.append(m_standing);
    m_root.append(m_answer_label);
    m_root.append(m_ack);
    m_root.append(m_ext);
    m_root.append(m_ver);
    m_root.append(m_con);
    m_root.append(m_ref);
    m_root.append(m_ground_box);
    m_root.append(m_consequence);
    m_root.append(m_no_paste);
    m_root.append(m_buttons);
    set_child(m_root);
}

void ReplyDialog::bind() {
    m_close.signal_clicked().connect([this] { set_visible(false); });
    m_record.signal_clicked().connect(sigc::mem_fun(*this, &ReplyDialog::on_record));
    signal_hide().connect(sigc::mem_fun(*this, &ReplyDialog::on_hidden));

    for (auto* c : {&m_ack, &m_ext, &m_ver, &m_con, &m_ref,
                    &m_g_exempt, &m_g_norecord, &m_g_unverified, &m_g_denied})
        c->signal_toggled().connect(sigc::mem_fun(*this, &ReplyDialog::restate));
}

void ReplyDialog::open(Gtk::Window& parent, const core::Broker& b,
                       const core::Case& k, const core::Statute* law,
                       const std::string& today) {
    m_broker   = b;
    m_case     = k;
    m_has_law  = (law != nullptr);
    m_law      = law ? *law : core::Statute{};
    m_today    = today;
    m_filed_on = k.requested;

    // Nothing pre-selected would leave the window with no answer and a live
    // Record button, so the mildest one leads: an acknowledgement changes
    // nothing about the case and nothing about the clock, which makes it the
    // only safe default. A window that opened on "They say they have removed
    // the record" would be one mis-click from a broker claim nobody made.
    m_ack.set_active(true);
    m_g_exempt.set_active(true);

    set_transient_for(parent);
    restate();
    present();
    m_ack.grab_focus();
}

core::Answer ReplyDialog::chosen_answer() const {
    if (m_ref.get_active()) return core::Answer::Refused;
    if (m_con.get_active()) return core::Answer::Confirmed;
    if (m_ver.get_active()) return core::Answer::Verification;
    if (m_ext.get_active()) return core::Answer::Extended;
    return core::Answer::Acknowledged;
}

core::Refusal ReplyDialog::chosen_ground() const {
    if (m_g_denied.get_active())     return core::Refusal::Denied;
    if (m_g_unverified.get_active()) return core::Refusal::Unverified;
    if (m_g_norecord.get_active())   return core::Refusal::NoRecord;
    return core::Refusal::Exempt;
}

void ReplyDialog::restate() {
    const std::string who = m_broker.name.empty() ? m_broker.id : m_broker.name;

    // Where it stands BEFORE this reply, so the consequence line below has
    // something to be a change from.
    if (m_filed_on.empty())
        m_standing.set_text("No request has gone out on this case yet.");
    else if (m_has_law && m_law.respond_days > 0)
        m_standing.set_text("Sent to " + who + " on " + m_filed_on + ", under " +
                            m_law.name + ", which gives them " +
                            std::to_string(m_law.respond_days) + " days.");
    else
        m_standing.set_text("Sent to " + who + " on " + m_filed_on +
                            ". No law delr knows of sets a deadline for you, so "
                            "there is none to be past.");

    const core::Answer a = chosen_answer();
    m_ground_box.set_visible(a == core::Answer::Refused);

    // What Record will DO. The labels above say what happened; these say what
    // the app will make of it, and for two of the five the difference is the
    // whole reason the window exists.
    std::string s;
    switch (a) {
        case core::Answer::Acknowledged:
            s = "Recorded, and the clock keeps running unchanged. \"We received "
                "your request\" is the cheapest thing a business can send, and "
                "delr will go on counting the days.";
            break;

        case core::Answer::Extended: {
            const std::string by =
                (m_has_law && m_law.respond_days > 0 && !m_filed_on.empty())
                    ? core::statute_due_extended(m_law, m_filed_on)
                    : std::string{};
            s = by.empty()
                    ? "Recorded. There is no deadline here to extend, so this "
                      "changes nothing but the history."
                    : "The deadline moves to " + by +
                          ", and stays there — a later letter will not quietly "
                          "put it back. They are entitled to the time.";
            break;
        }

        case core::Answer::Verification:
            s = "This is NOT a refusal, and delr will not treat it as one. It "
                "means the ball is yours: they will not act until you prove who "
                "you are. The case stops counting against them and starts "
                "waiting on you.";
            break;

        case core::Answer::Confirmed:
            s = "delr will NOT mark the listing removed. That claim is the "
                "thing this program exists to check. What it does instead is "
                "record who says so and put a check on this case for today — "
                "and if the page still lists you afterwards, that is the "
                "sentence delr was built to print.";
            break;

        case core::Answer::Refused:
            switch (chosen_ground()) {
                case core::Refusal::Exempt:
                    s = "Recorded as a refusal, on a ground that is often "
                        "correct: a consumer report is outside the deletion "
                        "right, and eighteen of the companies in the roster are "
                        "regulated that way. The clock stops. delr will keep "
                        "checking the page — they may take it down anyway.";
                    break;
                case core::Refusal::NoRecord:
                    s = "Recorded. And this one is checkable: if the page still "
                        "lists you, their answer is contradicted by their own "
                        "website. Keep checking.";
                    break;
                case core::Refusal::Unverified:
                    s = "Recorded as a refusal. This one is yours to answer — "
                        "send more, or send it differently, then compose again.";
                    break;
                default:
                    s = "Recorded as a refusal with no ground offered. The "
                        "clock stops and the history now holds the date, the "
                        "channel and the answer, which is what a regulator's "
                        "complaint form asks for.";
                    break;
            }
            break;

        case core::Answer::None:
            break;
    }
    m_consequence.set_text(s);

    // A reply to a request that never went out is a reply to nothing, and
    // `apply_replied` would refuse it silently. Refusing it visibly is better.
    m_record.set_sensitive(!m_filed_on.empty());
}

void ReplyDialog::on_record() {
    if (m_filed_on.empty()) return;
    const core::Answer a = chosen_answer();
    m_replied.emit(m_case.id, a,
                   a == core::Answer::Refused ? chosen_ground()
                                              : core::Refusal::None);
    set_visible(false);
}

void ReplyDialog::on_hidden() {
    m_standing.set_text("");
    m_consequence.set_text("");
    m_case    = core::Case{};
    m_broker  = core::Broker{};
    m_law     = core::Statute{};
    m_has_law = false;
    m_today.clear();
    m_filed_on.clear();
}

}  // namespace delr
