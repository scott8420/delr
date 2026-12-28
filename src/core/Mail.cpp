#include "core/Mail.hpp"

#include "core/Chase.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>

namespace delr::core {

using nlohmann::json;

namespace {

std::string domain_of(const std::string& address) {
    const auto at = address.rfind('@');
    if (at == std::string::npos) return {};
    std::string d = address.substr(at + 1);
    std::transform(d.begin(), d.end(), d.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return d;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Narrow on purpose. This goes into an SMTP command, so quoting, spaces, angle
// brackets and control characters are out, whatever the grammar permits.
bool address_ok(const std::string& s) {
    const auto at = s.find('@');
    if (at == std::string::npos || at == 0 || at + 1 >= s.size()) return false;
    if (s.find('@', at + 1) != std::string::npos) return false;
    for (unsigned char c : s)
        if (c <= 0x20 || c >= 0x7f || c == '<' || c == '>' || c == '"' ||
            c == ',' || c == ';' || c == ':' || c == '\\' || c == '(' || c == ')')
            return false;
    return s.find('.', at) != std::string::npos;
}

bool host_ok(const std::string& s) {
    if (s.empty() || s.front() == '.' || s.front() == '-') return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '.' || c == '-';
    });
}

std::string base64(const std::string& in) {
    static const char* k =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    std::size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        const unsigned v = (static_cast<unsigned char>(in[i]) << 16) |
                           (static_cast<unsigned char>(in[i + 1]) << 8) |
                           static_cast<unsigned char>(in[i + 2]);
        out += k[v >> 18]; out += k[(v >> 12) & 63];
        out += k[(v >> 6) & 63]; out += k[v & 63];
    }
    if (i + 1 == in.size()) {
        const unsigned v = static_cast<unsigned char>(in[i]) << 16;
        out += k[v >> 18]; out += k[(v >> 12) & 63]; out += "==";
    } else if (i + 2 == in.size()) {
        const unsigned v = (static_cast<unsigned char>(in[i]) << 16) |
                           (static_cast<unsigned char>(in[i + 1]) << 8);
        out += k[v >> 18]; out += k[(v >> 12) & 63];
        out += k[(v >> 6) & 63]; out += '=';
    }
    return out;
}

// A header value: one line, and encoded words when it is not plain ASCII. Each
// word stays under the 75-character limit and never splits a character.
std::string header_text(std::string s) {
    bool plain = true;
    for (char& c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7f) c = ' ';
        else if (u >= 0x80) plain = false;
    }
    if (plain) return s;
    std::string out;
    std::size_t i = 0;
    while (i < s.size()) {
        std::size_t end = std::min(i + 42, s.size());
        while (end < s.size() && end > i &&
               (static_cast<unsigned char>(s[end]) & 0xc0) == 0x80)
            --end;
        if (end == i) end = std::min(i + 42, s.size());   // not UTF-8; just cut
        if (!out.empty()) out += "\r\n ";
        out += "=?UTF-8?B?" + base64(s.substr(i, end - i)) + "?=";
        i = end;
    }
    return out;
}

std::string display_name(const std::string& name) {
    const std::string h = header_text(name);
    if (h.rfind("=?", 0) == 0) return h;
    std::string q = "\"";
    for (char c : h) {
        if (c == '"' || c == '\\') q += '\\';
        q += c;
    }
    return q + "\"";
}

bool icloud(const std::string& address) {
    const std::string d = domain_of(address);
    return d == "icloud.com" || d == "me.com" || d == "mac.com";
}

}  // namespace

MailServer mail_server_guess(const std::string& address) {
    const std::string d = domain_of(address);
    if (d == "gmail.com" || d == "googlemail.com") return {"smtp.gmail.com", 465};
    if (d == "fastmail.com" || d == "fastmail.fm") return {"smtp.fastmail.com", 465};
    if (d == "yahoo.com")                          return {"smtp.mail.yahoo.com", 465};
    // support.apple.com/en-us/102525: 587 only.
    if (icloud(address))
        return {"smtp.mail.me.com", 587};
    return {};
}

std::vector<std::string> mail_settings_validate(const MailSettings& s) {
    std::vector<std::string> out;
    if (!address_ok(s.address)) out.push_back("The address companies see is not a complete email address yet.");
    if (!host_ok(s.server))     out.push_back("The outgoing mail server is not a server name.");
    // Some providers sign in with a name that is not an address. It is sent as
    // one field of a longer value, so no spaces or control characters.
    if (std::any_of(s.sign_in.begin(), s.sign_in.end(),
                    [](unsigned char c) { return c <= 0x20 || c >= 0x7f; }))
        out.push_back("The sign-in name has a space or an unusual character in it.");
    // The two submission ports. Both are encrypted from here; 25 is for servers
    // talking to each other and is not offered.
    if (s.port != 465 && s.port != 587)
        out.push_back("The port has to be 465 or 587.");
    return out;
}

std::vector<std::string> mail_settings_notes(const MailSettings& s, const Profile& p) {
    std::vector<std::string> out;
    const std::string a = lower(s.address);
    bool everyday = !a.empty() && a == lower(p.contact_email);
    for (const auto& e : p.emails)
        if (!a.empty() && a == lower(e)) everyday = true;
    if (everyday)
        out.push_back("This address is on your You page, so it is not a separate "
                      "mailbox. Every company delr writes to will have it.");
    const std::string d = domain_of(s.address);
    if (d == "outlook.com" || d == "hotmail.com" || d == "live.com" || d == "msn.com")
        out.push_back("Outlook.com reportedly no longer accepts passwords from "
                      "apps like delr, so this may not work.");
    return out;
}

std::string mail_password_help(const std::string& address) {
    const std::string kept = " It is kept in your desktop's keyring, never in "
                             "delr's files.";
    if (icloud(address))
        return "Not your normal password. Sign in at account.apple.com, open "
               "Sign-In and Security, then App-Specific Passwords, and make one "
               "for delr." + kept;
    if (mail_server_guess(address).host == "smtp.gmail.com")
        return "Not your normal password. Turn on 2-Step Verification for the "
               "Google account, then make one for delr at "
               "myaccount.google.com/apppasswords." + kept;
    return "Not your normal password. It is a separate one your email provider "
           "makes for one program, usually in its security settings." + kept;
}

std::string mail_sign_in_note(const MailSettings& s) {
    if (!icloud(s.address)) return {};
    if (s.sign_in.empty())
        return "An iCloud alias cannot sign in. Enter your main iCloud Mail "
               "address. If that is the address above, enter it again.";
    // The Apple Account name is often an address elsewhere, and Apple's mail
    // server does not ask for that one: support.apple.com/en-us/102525.
    if (!icloud(s.sign_in))
        return "Apple asks for your iCloud Mail address here, ending in "
               "@icloud.com, @me.com or @mac.com. That can be different from the "
               "email you use for your Apple Account.";
    return {};
}

MailNext mail_next(const MailSettings& saved, const MailSettings& shown, bool typed) {
    MailNext n;
    if (shown.address.empty()) return n;
    const bool have = mail_settings_validate(saved).empty();
    // First, so a mailbox saved before a rule below existed keeps working.
    if (have && !typed && shown.address == saved.address &&
        shown.sign_in == saved.sign_in && shown.server == saved.server &&
        shown.port == saved.port) {
        n.can_test = true;
        return n;
    }
    if (address_ok(shown.address) && shown.server.empty()) {
        n.text = "Enter your email provider's outgoing mail server. Its help pages "
                 "list it, often under “SMTP”.";
        return n;
    }
    const auto wrong = mail_settings_validate(shown);
    if (!wrong.empty()) {
        n.text = wrong.front();
        return n;
    }
    if (icloud(shown.address) && shown.sign_in.empty()) {
        n.text = "Next: enter the address you sign in with.";
        return n;
    }
    if (!typed && !have) {
        n.text = "Next: enter the app password.";
        return n;
    }
    if (!typed && shown.login() != saved.login()) {
        n.text = "The sign-in address changed, so enter the app password again.";
        return n;
    }
    n.text     = "Next: press Save. Then you can send yourself a test.";
    n.can_save = true;
    return n;
}

MailSettings mail_settings_load(const std::string& file, std::string* error) {
    if (error) error->clear();
    std::ifstream in(file);
    if (!in) return {};
    try {
        json j;
        in >> j;
        const json& o = j.at("mail");
        MailSettings s;
        s.address = o.value("address", "");
        s.server  = o.value("server", "");
        s.port    = o.value("port", 465);
        s.sign_in = o.value("sign_in", "");
        return s;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return {};
    }
}

bool mail_settings_save(const std::string& file, const MailSettings& s) {
    json o;
    o["address"] = s.address;
    o["server"]  = s.server;
    o["port"]    = s.port;
    if (!s.sign_in.empty()) o["sign_in"] = s.sign_in;
    json j;
    j["version"] = 1;
    j["mail"]    = std::move(o);

    // 0600 before the first byte, like the profile: it holds an address.
    {
        std::ofstream create(file, std::ios::app);
        if (!create) return false;
    }
    std::error_code ec;
    std::filesystem::permissions(
        file,
        std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
        std::filesystem::perm_options::replace, ec);
    std::ofstream out(file, std::ios::trunc);
    if (!out) return false;
    out << j.dump(2) << "\n";
    out.flush();
    return out.good();
}

MailRoute mail_route(const MailSettings& s, const Broker& b) {
    MailRoute r;
    if (!mail_settings_validate(s).empty()) return r;
    if (b.closed || compose_channel(b) != Method::Email) return r;
    if (!address_ok(b.opt_out_email)) return r;
    r.from = s.address;
    r.to   = b.opt_out_email;
    return r;
}

Profile mail_profile(const Profile& p, const MailRoute& route, const MailSettings& s) {
    Profile out = p;
    if (!route.ok()) return out;
    out.contact_email = route.from;
    const std::string hidden = lower(s.sign_in);
    if (!hidden.empty() && hidden != lower(route.from))
        out.emails.erase(std::remove_if(out.emails.begin(), out.emails.end(),
                                        [&](const std::string& e) { return lower(e) == hidden; }),
                         out.emails.end());
    return out;
}

OutMail compose_test(const MailSettings& s) {
    OutMail m;
    if (mail_settings_validate(s).empty()) m.route.from = m.route.to = s.address;
    m.subject = "delr test";
    m.body    = "delr can send from this mailbox.\n\n"
                "delr sent this as " + s.address + ". Check that the sender above "
                "shows that address: it is what companies will see.\n";
    // Said without giving the sign-in name, which has no business in a message.
    if (!s.sign_in.empty() && s.sign_in != s.address)
        m.body += "\nYour provider adds lines of its own on the way. Open this "
                  "message's full headers and search them for the address you sign "
                  "in with. If it is there, companies would see it too.\n";
    return m;
}

OutMail compose_follow_up(const Profile& p, const MailSettings& s, const Broker& b,
                          const Case& k, const Statute& law,
                          const std::string& filed_on, const std::string& due_on) {
    OutMail m;
    m.route = mail_route(s, b);
    if (p.full_name.empty()) m.route = MailRoute{};
    m.from_name = p.full_name;
    m.subject   = "Follow-up: request to delete personal information — " + p.full_name;

    m.body = "To whom it concerns,\n\n"
             "On " + filed_on + " I asked " +
             (b.name.empty() ? std::string("you") : b.name) +
             " to delete the personal information you hold about me";
    if (!k.url.empty())
        m.body += ", including the record published at:\n\n    " + k.url + "\n";
    else
        m.body += ".\n";
    m.body += "\nThe name on that record is " + p.full_name + ".\n\n";
    // What is known: nothing was recorded as an answer. Not "you never replied",
    // which delr cannot see.
    m.body += "I have no record of your answer. Under the " + law.name;
    if (!law.citation.empty()) m.body += " (" + law.citation + ")";
    m.body += ", one was due by " + due_on + ".\n\n"
              "Please complete the deletion and confirm it in writing, or tell me "
              "on what ground you decline.";
    m.body += "\n\nPlease reply to " + m.route.from + ".\n\n" + p.full_name + "\n";
    return m;
}

std::string mail_wire(const OutMail& m, const std::string& date, const std::string& id) {
    // Lines as mail wants them, then encoded: a name or a statute may hold
    // characters an old server would mangle.
    std::string text;
    for (std::size_t i = 0; i < m.body.size(); ++i) {
        if (m.body[i] == '\r') continue;
        if (m.body[i] == '\n') text += "\r\n";
        else                   text += m.body[i];
    }
    const std::string b64 = base64(text);

    std::string w;
    w += "Date: " + header_text(date) + "\r\n";
    w += "From: ";
    if (!m.from_name.empty()) w += display_name(m.from_name) + " ";
    w += "<" + m.route.from + ">\r\n";
    w += "To: <" + m.route.to + ">\r\n";
    w += "Subject: " + header_text(m.subject) + "\r\n";
    w += "Message-ID: <" + id + "@" + domain_of(m.route.from) + ">\r\n";
    w += "MIME-Version: 1.0\r\n"
         "Content-Type: text/plain; charset=utf-8\r\n"
         "Content-Transfer-Encoding: base64\r\n\r\n";
    for (std::size_t i = 0; i < b64.size(); i += 76) w += b64.substr(i, 76) + "\r\n";
    return w;
}

// ── May a follow-up go ───────────────────────────────────────────────────────

namespace {

bool sent_by_delr(const Journal& j, const std::string& case_id) {
    for (const auto& e : j)
        if (e.case_id == case_id && e.kind == Kind::Mailed &&
            e.mail == MailKind::Request && e.delivery == Delivery::Accepted)
            return true;
    return false;
}

// `due_on` is the deadline in force. One claimed later moves it, and a missed
// extension is a new miss with a follow-up of its own.
bool follow_up_owed(const Journal& j, const std::string& case_id,
                    const std::string& due_on, const std::string& today) {
    int refused = 0;
    const Entry* last = nullptr;
    for (const auto& e : j) {
        if (e.case_id != case_id || e.kind != Kind::Mailed ||
            e.mail != MailKind::FollowUp)
            continue;
        if (!date_valid(e.date) || date_compare(e.date, due_on) <= 0) continue;
        last = &e;
        if (e.delivery == Delivery::Refused) ++refused;
    }
    if (!last) return true;
    // The two endings that are certainly not a delivery. Everything else,
    // a Trying with no ending included, counts as sent.
    if (last->delivery != Delivery::Refused && last->delivery != Delivery::NotSent)
        return false;
    return refused < 3 && date_compare(last->date, today) < 0;
}

}  // namespace

const Case* mail_next_follow_up(const Allowance& a, const Caseload& c,
                                const Roster& roster, const Journal& j,
                                const MailSettings& s, const Statute* law,
                                const std::string& today, std::int64_t now_s) {
    if (!allowance_may(a, Act::SendFollowUp, now_s)) return nullptr;
    if (!law || !date_valid(today)) return nullptr;

    int tried_today = 0;
    for (const auto& e : j)
        if (e.kind == Kind::Mailed && e.mail == MailKind::FollowUp &&
            e.date == today) {
            if (e.delivery == Delivery::NotSent) return nullptr;
            if (e.delivery == Delivery::Trying) ++tried_today;
        }
    if (tried_today >= kMaxFollowUpsPerDay) return nullptr;

    // `chase_queue` puts the longest overdue first.
    for (const ChaseRow& row : chase_queue(c, j, law, today)) {
        if (row.chase.standing != Standing::Overdue) continue;
        const Case& k = *row.c;
        if (k.outcome == Outcome::NotFound) continue;
        const Broker* b = roster_find(roster, k.broker_id);
        if (!b || !mail_route(s, *b).ok()) continue;
        if (!sent_by_delr(j, k.id)) continue;
        if (!follow_up_owed(j, k.id, row.chase.due_on, today)) continue;
        return &k;
    }
    return nullptr;
}

std::string mail_unresolved_on(const Journal& j, const std::string& case_id) {
    std::string on;
    for (const auto& e : j) {
        if (e.case_id != case_id || e.kind != Kind::Mailed) continue;
        const bool open = e.delivery == Delivery::Trying || e.delivery == Delivery::Unknown;
        on = open ? e.date : std::string{};
    }
    return on;
}

}  // namespace delr::core
