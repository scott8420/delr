#pragma once
#include <string>
#include <vector>

#include "core/Allowance.hpp"
#include "core/Broker.hpp"
#include "core/Case.hpp"
#include "core/Compose.hpp"
#include "core/Journal.hpp"
#include "core/Profile.hpp"
#include "core/Statute.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Mail -- the mailbox delr sends from, and when it may.
//
// Scott's decision, 2026-12-28: delr may send email, from a mailbox used only
// for this. A person approves the first request to each company by pressing Send
// under the text. Follow-ups go out by themselves while the allowance says so.
//
// Nothing here sends. This decides what a message says, where it goes, and
// whether a follow-up is owed; `net/Mail` carries it.
//
// ── A FOLLOW-UP TELLS THEM NOTHING NEW ──────────────────────────────────────
// It repeats the name, the listing and the date of the first request, and goes
// only where delr itself sent that request. Someone who wrote from their own
// mail program would be handing the company a second address if delr chased it.
//
// ── NEVER TWICE BY ACCIDENT ─────────────────────────────────────────────────
// Every attempt is written to the history BEFORE it is made, and an attempt
// with no known ending counts as sent. A connection that dies after the message
// was handed over may still have delivered it, and a missing follow-up costs a
// company less patience than a repeated one costs the sender.
//
// ── WHAT IS NOT KEPT ────────────────────────────────────────────────────────
// The password is in the desktop keyring, never in these settings. The history
// records what kind of message, to which company, and how it ended: no address,
// no subject, no text, and not the mail server's own words, which often quote
// the address back.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr::core {

struct MailSettings {
    std::string address;   // the mailbox, and what a company replies to
    std::string server;    // smtp.example.com
    int         port = 465;
    // What the provider wants at sign-in, where that is not `address`: an alias
    // is signed in to as the account behind it. Private. It goes to the mail
    // server as the user name and into no message, log or history row.
    std::string sign_in;

    const std::string& login() const { return sign_in.empty() ? address : sign_in; }
};

// The server and port for an address where they are well known. An empty server
// means not known.
struct MailServer {
    std::string host;
    int         port = 465;
};
MailServer mail_server_guess(const std::string& address);

// Empty when usable. Nothing in the text quotes the address.
std::vector<std::string> mail_settings_validate(const MailSettings& s);

// Worth saying, not worth refusing over: the address is one the profile already
// lists, so it is not separate; or the provider is reported to refuse passwords.
std::vector<std::string> mail_settings_notes(const MailSettings& s, const Profile& p);

// How to get an app password from the provider of this address, in steps a
// person who has never made one can follow.
std::string mail_password_help(const std::string& address);

// Worth saying under the sign-in box, or empty.
std::string mail_sign_in_note(const MailSettings& s);

// What the boxes as they stand allow, and the one thing to do next. `text` is
// empty when nothing has been typed, or when all is saved and can be tested.
// `typed` is whether a password is in the box.
struct MailNext {
    std::string text;
    bool can_save = false;
    bool can_test = false;
};
MailNext mail_next(const MailSettings& saved, const MailSettings& shown, bool typed);

MailSettings mail_settings_load(const std::string& file, std::string* error = nullptr);
bool         mail_settings_save(const std::string& file, const MailSettings& s);

// Who one message is from and to. Asked per company and never assumed: with an
// alias service each company has its own sender address, and mail is sent to a
// relay address instead of the company's.
struct MailRoute {
    std::string from, to;
    bool ok() const { return !from.empty() && !to.empty(); }
};
MailRoute mail_route(const MailSettings& s, const Broker& b);

// A profile whose reply address is the one this company will see, for composing
// a request delr is going to send. The private sign-in address is taken out of
// it, so "Other addresses" cannot put it in the text.
Profile mail_profile(const Profile& p, const MailRoute& route, const MailSettings& s);

struct OutMail {
    MailRoute   route;
    std::string from_name;
    std::string subject;
    std::string body;
};

// The follow-up to a request already sent. Its route is not ok() when there is
// no way to send it: no email channel, a closed company, no name to sign with.
OutMail compose_follow_up(const Profile& p, const MailSettings& s, const Broker& b,
                          const Case& k, const Statute& law,
                          const std::string& filed_on, const std::string& due_on);

// The message "Send myself a test" sends: to the mailbox, from the mailbox, by
// the same route a company's would take.
OutMail compose_test(const MailSettings& s);

// The bytes on the wire. `date` is an RFC 5322 date and `id` the left half of a
// Message-ID; the core has no clock and no dice. Line breaks in a header value
// become spaces, so nothing typed into a name or a roster file can add a header.
std::string mail_wire(const OutMail& m, const std::string& date, const std::string& id);

// ── May a follow-up go, and to whom ─────────────────────────────────────────

// Enough to work through a backlog, few enough that a fault cannot turn the
// mailbox into a nuisance.
constexpr int kMaxFollowUpsPerDay = 10;

// The next case owed a follow-up, or null. All of these:
//   - the allowance covers sending follow-ups right now
//   - the request is Overdue under a law, by `chase_for`, so anything the user
//     recorded as an answer stops it
//   - delr sent the original request itself
//   - no follow-up since the deadline now in force passed. One the provider
//     refused is tried again another day, three times in all; one that never
//     got that far is tried again another day
//   - today has not already met a problem on our side. A wrong password would
//     otherwise be offered once per case, which is how accounts get locked
//   - the last look did not find the listing gone
//   - the company still takes email and is still in business
const Case* mail_next_follow_up(const Allowance& a, const Caseload& c,
                                const Roster& roster, const Journal& j,
                                const MailSettings& s, const Statute* law,
                                const std::string& today, std::int64_t now_s);

// The date delr last tried to send anything on this case and did not learn the
// ending, or empty. Shown before a person sends again.
std::string mail_unresolved_on(const Journal& j, const std::string& case_id);

}  // namespace delr::core
