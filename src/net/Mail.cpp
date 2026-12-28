#include "net/Mail.hpp"

#include "net/Fetch.hpp"
#include "net/Observer.hpp"

#include <algorithm>
#include <cstring>
#include <ctime>
#include <random>

#ifdef DELR_HAVE_CURL
#include <curl/curl.h>
#endif

namespace delr::net {

const char* mail_error_name(MailError e) {
    switch (e) {
        case MailError::None:        return "none";
        case MailError::NotBuilt:    return "not-built";
        case MailError::NoPassword:  return "no-password";
        case MailError::Tunnel:      return "tunnel";
        case MailError::Unreachable: return "unreachable";
        case MailError::Tls:         return "tls";
        case MailError::Login:       return "login";
        case MailError::Rejected:    return "rejected";
        case MailError::Lost:        return "lost";
    }
    return "not-built";
}

const char* mail_error_text(MailError e) {
    switch (e) {
        case MailError::None:
            return "Your mail provider accepted it.";
        case MailError::NotBuilt:
            return "This build has no network support, so nothing was sent.";
        case MailError::NoPassword:
            return "The mailbox password could not be read from your keyring, so "
                   "nothing was sent. Unlock it, or enter the password again "
                   "under “Mailbox…”.";
        case MailError::Tunnel:
            return "The tunnel check did not pass, so nothing was sent.";
        case MailError::Unreachable:
            return "Your mail server could not be reached, so nothing was sent. "
                   "Check the server name and port. Some VPNs block mail.";
        case MailError::Tls:
            return "Your mail server could not be trusted or did not offer "
                   "encryption, so nothing was sent.";
        case MailError::Login:
            return "Your mail provider turned the password down, so nothing was "
                   "sent. Most need an app password, not your normal one. An alias "
                   "also needs the main address it belongs to, under “Sign-in”.";
        case MailError::Rejected:
            return "Your mail provider would not take the message, so it was not "
                   "sent. It may not allow this sender address.";
        case MailError::Lost:
            return "The connection dropped after the message was handed over. It "
                   "may have gone. Look in the mailbox's Sent folder.";
    }
    return "";
}

#ifndef DELR_HAVE_CURL

MailResult send_mail(const core::OutMail&, const core::MailSettings&,
                     const std::string&, const core::EgressPolicy&, std::int64_t) {
    return {};
}

#else

namespace {

struct Source {
    const std::string* text;
    std::size_t        at   = 0;
    bool               done = false;   // the whole message was read off us
};

std::size_t read_cb(char* buf, std::size_t size, std::size_t n, void* p) {
    auto* s = static_cast<Source*>(p);
    const std::size_t take = std::min(size * n, s->text->size() - s->at);
    std::memcpy(buf, s->text->data() + s->at, take);
    s->at += take;
    if (s->at == s->text->size()) s->done = true;
    return take;
}

// UTC, so the header does not say what part of the world this came from.
std::string rfc_date() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    gmtime_r(&t, &tm);
    static const char* days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char* mons[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                 "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char b[64];
    std::snprintf(b, sizeof b, "%s, %02d %s %04d %02d:%02d:%02d +0000",
                  days[tm.tm_wday], tm.tm_mday, mons[tm.tm_mon], tm.tm_year + 1900,
                  tm.tm_hour, tm.tm_min, tm.tm_sec);
    return b;
}

std::string random_id() {
    std::random_device rd;
    static const char* hex = "0123456789abcdef";
    std::string s;
    for (int i = 0; i < 32; ++i) s += hex[rd() % 16];
    return s;
}

}  // namespace

MailResult send_mail(const core::OutMail& m, const core::MailSettings& s,
                     const std::string& password, const core::EgressPolicy& policy,
                     std::int64_t now_s) {
    MailResult out;
    if (!m.route.ok() || !core::mail_settings_validate(s).empty()) return out;
    if (password.empty()) {
        out.error = MailError::NoPassword;
        return out;
    }

    const core::EgressObservation obs =
        preflight(policy, observer_config(policy), now_s);
    out.verdict = core::egress_check(policy, obs, now_s);
    if (!core::verdict_clear(out.verdict)) {
        out.error = MailError::Tunnel;
        return out;
    }
    const FetchBinding binding = fetch_binding_from(policy, obs);
    if (binding.bind_address.empty() ||
        (!binding.dns_servers.empty() && !fetch_can_pin_dns())) {
        out.error = MailError::Tunnel;
        return out;
    }
    fetch_backend();   // runs the library's one-time setup

    CURL* h = curl_easy_init();
    if (!h) return out;

    const std::string wire = core::mail_wire(m, rfc_date(), random_id());
    Source src{&wire};
    // The path is the name we greet the server with. Left out, curl gives this
    // computer's own name, which ends up in the headers the company receives.
    const std::string url = (s.port == 465 ? "smtps://" : "smtp://") + s.server +
                            ":" + std::to_string(s.port) + "/localhost";
    const std::string iface = "host!" + binding.bind_address;
    const std::string from  = "<" + m.route.from + ">";
    curl_slist* to = curl_slist_append(nullptr, ("<" + m.route.to + ">").c_str());

    curl_easy_setopt(h, CURLOPT_URL, url.c_str());
    curl_easy_setopt(h, CURLOPT_PROTOCOLS_STR, "smtp,smtps");
    curl_easy_setopt(h, CURLOPT_USE_SSL, static_cast<long>(CURLUSESSL_ALL));
    curl_easy_setopt(h, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(h, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(h, CURLOPT_INTERFACE, iface.c_str());
    if (!binding.proxy.empty()) {
        curl_easy_setopt(h, CURLOPT_PROXY, binding.proxy.c_str());
        curl_easy_setopt(h, CURLOPT_PROXYTYPE, CURLPROXY_SOCKS5_HOSTNAME);
    }
    if (!binding.dns_servers.empty())
        curl_easy_setopt(h, CURLOPT_DNS_SERVERS, binding.dns_servers.c_str());
    curl_easy_setopt(h, CURLOPT_USERNAME, s.login().c_str());
    curl_easy_setopt(h, CURLOPT_PASSWORD, password.c_str());
    curl_easy_setopt(h, CURLOPT_MAIL_FROM, from.c_str());
    curl_easy_setopt(h, CURLOPT_MAIL_RCPT, to);
    curl_easy_setopt(h, CURLOPT_UPLOAD, 1L);
    curl_easy_setopt(h, CURLOPT_READFUNCTION, read_cb);
    curl_easy_setopt(h, CURLOPT_READDATA, &src);
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(h, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);

    const CURLcode rc = curl_easy_perform(h);
    long code = 0;
    curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(to);
    curl_easy_cleanup(h);

    if (rc == CURLE_OK) {
        out.error    = MailError::None;
        out.delivery = core::Delivery::Accepted;
        return out;
    }
    // The server's last word was a no, so there is no doubt about delivery.
    if (code >= 400) {
        out.error = (rc == CURLE_LOGIN_DENIED || code == 535 || code == 534)
                        ? MailError::Login
                        : MailError::Rejected;
        if (out.error == MailError::Rejected) out.delivery = core::Delivery::Refused;
        return out;
    }
    // Everything was handed over and no answer came. This is the one ending
    // that must not be read as "try again".
    if (src.done) {
        out.error    = MailError::Lost;
        out.delivery = core::Delivery::Unknown;
        return out;
    }
    switch (rc) {
        case CURLE_LOGIN_DENIED:
            out.error = MailError::Login;
            break;
        case CURLE_USE_SSL_FAILED:
        case CURLE_PEER_FAILED_VERIFICATION:
        case CURLE_SSL_CONNECT_ERROR:
        case CURLE_SSL_CACERT_BADFILE:
        case CURLE_SSL_ISSUER_ERROR:
            out.error = MailError::Tls;
            break;
        default:
            out.error = MailError::Unreachable;
            break;
    }
    return out;
}

#endif  // DELR_HAVE_CURL

}  // namespace delr::net
