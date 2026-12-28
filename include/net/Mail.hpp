#pragma once
#include <cstdint>
#include <string>

#include "core/Egress.hpp"
#include "core/Journal.hpp"
#include "core/Mail.hpp"

// One message, handed to the user's own mail provider.
//
// Behind the same gate as every fetch: preflight, `egress_check`, and a bind to
// the tunnel's address. Encryption is required and the server's certificate is
// checked; there is no plain-text path and no option for one.
//
// Blocks for a few round trips. The password is used for the one connection.
namespace delr::net {

// Named, because each has a different thing to do about it.
enum class MailError {
    None,
    NotBuilt,
    NoPassword,  // the keyring had none, or stayed locked
    Tunnel,      // the tunnel check refused. `verdict` says why
    Unreachable, // no connection to the mail server
    Tls,         // no trustworthy encryption with it
    Login,       // it turned the password down
    Rejected,    // it would not take this message
    Lost         // the connection died after the message was handed over
};

const char* mail_error_name(MailError e);
const char* mail_error_text(MailError e);   // no address, no server reply

struct MailResult {
    MailError      error    = MailError::NotBuilt;
    core::Verdict  verdict  = core::Verdict::Unconfigured;
    // Accepted, NotSent, Refused or Unknown. Accepted means the provider took it, not
    // that the company has it.
    core::Delivery delivery = core::Delivery::NotSent;
};

MailResult send_mail(const core::OutMail& m, const core::MailSettings& s,
                     const std::string& password, const core::EgressPolicy& policy,
                     std::int64_t now_s);

}  // namespace delr::net
