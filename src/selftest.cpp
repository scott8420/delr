// The core's selftest -- exercises the GTK-free core with no display.
// CANON: an un-run reference is worse than nothing; it looks authoritative and
// lies. Everything in core/ is exercised here or it doesn't ship.
//
// NOT a separate binary. It compiles into delr and runs as `delr --selftest`,
// and build.sh invokes it after every build, so a broken core fails the build
// rather than waiting for someone to remember a second executable exists.
#include "selftest.hpp"
#include "core/Allowance.hpp"
#include "core/Broker.hpp"
#include "core/Case.hpp"
#include "core/Chase.hpp"
#include "core/Corrections.hpp"
#include "core/Compose.hpp"
#include "core/Egress.hpp"
#include "core/Guide.hpp"
#include "core/Notices.hpp"
#include "core/Intake.hpp"
#include "core/Journal.hpp"
#include "core/Landing.hpp"
#include "core/Mail.hpp"
#include "net/Mail.hpp"
#include "core/PageRules.hpp"
#include "core/Probe.hpp"
#include "core/Profile.hpp"
#include "core/RosterImport.hpp"
#include "core/Statute.hpp"
#include "core/Teach.hpp"
#include "net/Fetch.hpp"
#include "net/Observer.hpp"
#include "Paths.hpp"
#include "StateLock.hpp"

#include <cstdio>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <string>

using namespace delr::core;

namespace {
int g_pass = 0, g_fail = 0;

void check(bool cond, const std::string& what) {
    if (cond) { ++g_pass; std::printf("  pass  %s\n", what.c_str()); }
    else      { ++g_fail; std::printf("  FAIL  %s\n", what.c_str()); }
}

std::string tmp_path(const char* leaf) {
    const char* dir = std::getenv("TMPDIR");
    return std::string(dir ? dir : "/tmp") + "/" + leaf;
}

Case mkcase(const std::string& id, const std::string& broker) {
    Case k;
    k.id = id;
    k.broker_id = broker;
    k.url = "https://" + broker + ".example/listing/" + id;
    k.first_seen = "2026-01-15";
    k.next_check = "2026-03-01";
    return k;
}

Broker mk(const std::string& id, Method m) {
    Broker b;
    b.id = id;
    b.name = id + " Inc";
    b.site = "https://" + id + ".example";
    b.method = m;
    if (m == Method::Web)   b.opt_out_url = "https://" + id + ".example/optout";
    if (m == Method::Email) b.opt_out_email = "privacy@" + id + ".example";
    return b;
}
// A policy and an observation that agree: the tunnel is up, bound, at a known
// exit, with lookups proxied. Every egress test below is this pair with exactly
// one thing broken.
EgressPolicy mkpolicy() {
    EgressPolicy p;
    p.interface_name = "wg0";
    p.accepted_exits = {"203.0.113.9"};
    p.naked_exit     = "198.51.100.7";
    p.dns            = DnsMode::Proxied;
    p.proxy          = "socks5h://127.0.0.1:1080";
    p.preflight_ttl_s = 300;
    return p;
}

EgressObservation mkobs() {
    EgressObservation o;
    o.interface_present = true;
    o.interface_up      = true;
    o.interface_address = "10.7.0.2";
    o.bound             = true;
    o.bound_address     = "10.7.0.2";
    o.observed_exit     = "203.0.113.9";
    o.canary            = Canary::Clean;
    o.observed_at_s     = 1000;
    return o;
}
const std::int64_t kNow = 1100;   // 100s after the observation; ttl is 300
}  // namespace

namespace delr::selftest {

// In its own file: this one is where every branch meets.
void trend_checks(void (*check)(bool, const std::string&));

int run() {
    std::printf("delr selftest\n\n");

    std::printf("method round-trip\n");
    for (auto m : {Method::Web, Method::Email, Method::Postal,
                   Method::Phone, Method::Drop, Method::Unknown}) {
        check(method_from(method_name(m)) == m,
              std::string("method '") + method_name(m) + "' survives name->from");
    }

    std::printf("\nroster lookup\n");
    Roster r{mk("alpha", Method::Web), mk("beta", Method::Email)};
    check(roster_find(r, "alpha") != nullptr, "find hits a present id");
    check(roster_find(r, "nope")  == nullptr, "find misses an absent id");
    check(roster_find(r, "beta")->method == Method::Email, "find returns the right entry");

    std::printf("\nroster validation\n");
    check(roster_validate(r).empty(), "a clean roster reports no problems");

    Roster dup{mk("alpha", Method::Web), mk("alpha", Method::Web)};
    check(roster_validate(dup).size() == 1, "duplicate id is caught");

    Roster bad_web{mk("gamma", Method::Web)};
    bad_web[0].opt_out_url.clear();
    check(roster_validate(bad_web).size() == 1, "web method with no url is caught");

    Roster bad_mail{mk("delta", Method::Email)};
    bad_mail[0].opt_out_email.clear();
    check(roster_validate(bad_mail).size() == 1, "email method with no address is caught");

    Roster unknown{mk("eps", Method::Unknown)};
    check(!roster_validate(unknown).empty(), "unknown method is caught");

    Roster noid{mk("zeta", Method::Web)};
    noid[0].id.clear();
    check(!roster_validate(noid).empty(), "empty id is caught");

    Roster bad_days{mk("eta", Method::Web)};
    bad_days[0].recheck_days = 0;
    check(!roster_validate(bad_days).empty(), "non-positive recheck_days is caught");

    std::printf("\npersistence pump (round-trip fidelity)\n");
    const std::string f = tmp_path("delr_selftest_roster.json");
    Roster src{mk("spokeo", Method::Web), mk("acxiom", Method::Email),
               mk("statewide", Method::Drop)};
    src[0].requires_id = true;
    src[0].recheck_days = 30;
    src[2].ca_registered = true;
    src[1].notes = "responds slowly";
    // The host list and the two registry flags ride the same pump and must not
    // be able to skew from it -- a field added to the struct and forgotten in
    // encode is a field that silently empties on every save.
    src[0].hosts = {"spokeo.example", "thatsthem.example"};
    src[1].fcra_regulated = true;
    src[2].collects_geo = true;

    check(roster_save(f, src), "save writes the file");

    std::string err;
    Roster back = roster_load(f, &err);
    check(err.empty(), "load reports no error");
    check(back.size() == src.size(), "load returns the same count");

    bool identical = back.size() == src.size();
    for (std::size_t i = 0; identical && i < src.size(); ++i) {
        const auto& a = src[i];
        const auto& b = back[i];
        identical = a.id == b.id && a.name == b.name && a.site == b.site &&
                    a.method == b.method && a.opt_out_url == b.opt_out_url &&
                    a.opt_out_email == b.opt_out_email &&
                    a.requires_id == b.requires_id &&
                    a.recheck_days == b.recheck_days &&
                    a.ca_registered == b.ca_registered && a.notes == b.notes &&
                    a.hosts == b.hosts && a.fcra_regulated == b.fcra_regulated &&
                    a.collects_geo == b.collects_geo;
    }
    check(identical, "every field survives the round trip");
    check(roster_validate(back).empty(), "the reloaded roster validates");

    std::printf("\nfirst-run tolerance\n");
    std::string err2;
    Roster missing = roster_load(tmp_path("delr_no_such_file.json"), &err2);
    check(missing.empty(), "an absent file yields an empty roster");
    check(err2.empty(), "an absent file is not an error");

    std::remove(f.c_str());

    // ── the caseload ─────────────────────────────────────────────────────────

    std::printf("\ncase enum round-trips\n");
    for (auto v : {Status::Found, Status::Requested, Status::Removed,
                   Status::Relisted, Status::Abandoned, Status::Unknown})
        check(status_from(status_name(v)) == v,
              std::string("status '") + status_name(v) + "' survives name->from");
    for (auto v : {Provenance::None, Provenance::BrokerClaim,
                   Provenance::PlatformClaim, Provenance::SelfVerified})
        check(provenance_from(provenance_name(v)) == v,
              std::string("provenance '") + provenance_name(v) + "' survives name->from");
    for (auto v : {Outcome::Listed, Outcome::NotFound,
                   Outcome::Indeterminate, Outcome::Never})
        check(outcome_from(outcome_name(v)) == v,
              std::string("outcome '") + outcome_name(v) + "' survives name->from");
    for (auto v : {Reason::None, Reason::NoTunnel, Reason::Blocked, Reason::Captcha,
                   Reason::RateLimited, Reason::Timeout, Reason::BadResponse,
                   Reason::UrlDead, Reason::NoRule, Reason::PageUnreadable})
        check(reason_from(reason_name(v)) == v,
              std::string("reason '") + reason_name(v) + "' survives name->from");
    for (auto v : {Field::Name, Field::Aliases, Field::Age, Field::Dob,
                   Field::Address, Field::AddressHistory, Field::Phone,
                   Field::Email, Field::Relatives, Field::Employer, Field::Other})
        check(field_from(field_name(v)) == v,
              std::string("field '") + field_name(v) + "' survives name->from");

    std::printf("\ndate arithmetic\n");
    check(date_valid("2026-02-28"), "a real date validates");
    check(!date_valid("2026-02-30"), "february 30th is rejected");
    check(!date_valid("2025-02-29"), "a non-leap february 29th is rejected");
    check(date_valid("2024-02-29"),  "a leap february 29th is accepted");
    check(!date_valid("2026-13-01"), "month 13 is rejected");
    check(!date_valid("26-01-01"),   "a short form is rejected");
    check(!date_valid(""),           "an empty string is not a date");
    check(date_add_days("2024-02-28", 1) == "2024-02-29", "leap day is counted");
    check(date_add_days("1900-02-28", 1) == "1900-03-01", "1900 is not a leap year");
    check(date_add_days("2000-02-28", 1) == "2000-02-29", "2000 is a leap year");
    check(date_add_days("2026-12-31", 1) == "2027-01-01", "the year rolls over");
    check(date_add_days("2026-01-15", 45) == "2026-03-01", "45 days lands correctly");
    check(date_add_days("2026-03-01", -45) == "2026-01-15", "and reverses exactly");
    check(date_add_days("nonsense", 45).empty(), "a bad date yields no date");
    check(date_compare("2026-01-01", "2026-01-02") < 0, "compare orders dates");

    std::printf("\ncase lookup and due list\n");
    Caseload cl{mkcase("c1", "spokeo"), mkcase("c2", "acxiom"), mkcase("c3", "radaris")};
    cl[1].next_check = "2026-02-01";      // due earlier
    cl[2].next_check = "2026-09-01";      // not yet due
    check(caseload_find(cl, "c2") != nullptr, "find hits a present id");
    check(caseload_find(cl, "nope") == nullptr, "find misses an absent id");

    auto due = caseload_due(cl, "2026-03-01");
    check(due.size() == 2, "only cases at or past their date are due");
    check(due[0]->id == "c2", "the longest overdue sorts first");

    Caseload term{mkcase("t1", "spokeo"), mkcase("t2", "spokeo")};
    term[0].status = Status::Abandoned;
    term[1].status = Status::Relisted;
    check(caseload_due(term, "2026-09-01").empty(),
          "abandoned and relisted cases are never due");

    std::printf("\napply_check\n");
    Case base = mkcase("c9", "spokeo");
    Case blocked = apply_check(base, Outcome::Indeterminate, Reason::Blocked,
                               "2026-03-01", 45);
    check(blocked.outcome == Outcome::Indeterminate, "the outcome is recorded");
    check(blocked.reason == Reason::Blocked, "the reason rides with it");
    check(blocked.consecutive_failures == 1, "a failed check counts");
    check(blocked.last_attempt == "2026-03-01", "the attempt is dated");
    check(blocked.last_verified.empty(), "a blocked check verifies nothing");
    check(blocked.next_check == "2026-04-15", "a blocked case is still scheduled");
    check(blocked.status == base.status, "a check never moves the status");

    Case again = apply_check(blocked, Outcome::Indeterminate, Reason::NoTunnel,
                             "2026-04-15", 45);
    check(again.consecutive_failures == 2, "failures accumulate");
    check(again.reason == Reason::NoTunnel, "the newest reason replaces the old");

    Case clean = apply_check(again, Outcome::NotFound, Reason::None,
                             "2026-05-30", 45);
    check(clean.consecutive_failures == 0, "a clean fetch clears the streak");
    check(clean.reason == Reason::None, "a clean fetch carries no reason");
    check(clean.last_verified == "2026-05-30", "a clean fetch dates the verification");
    check(clean.status != Status::Removed, "not-found does not itself declare removal");

    Case still = apply_check(again, Outcome::Listed, Reason::None, "2026-05-30", 45);
    check(still.consecutive_failures == 0, "listed is also a clean fetch");
    check(still.last_verified == "2026-05-30", "listed verifies too");

    std::printf("\nrelist succession\n");
    Case old = mkcase("c1", "spokeo");
    old.status = Status::Removed;
    old.provenance = Provenance::SelfVerified;
    old.exposes = {Field::Name, Field::Address};
    Case next = relist_successor(old, "c1b", "2026-06-01");
    check(next.supersedes == "c1", "the successor points back");
    check(next.broker_id == old.broker_id && next.url == old.url,
          "broker and url carry over");
    check(next.status == Status::Found, "the successor starts fresh");
    check(next.provenance == Provenance::None, "the old proof does not transfer");
    check(next.exposes.size() == 2, "the observed fields carry over as a start");

    std::printf("\nlog safety\n");
    Case pii = mkcase("c7", "spokeo");
    pii.note = "SECRET";
    const std::string ref = log_ref(pii);
    check(ref.find(pii.url) == std::string::npos, "log_ref never carries the url");
    check(ref.find("SECRET") == std::string::npos, "log_ref never carries the note");
    check(ref.find("c7") != std::string::npos, "log_ref does carry the case id");

    std::printf("\ncase validation\n");
    check(caseload_validate(cl).empty(), "a clean caseload reports no problems");

    Caseload dupc{mkcase("d", "spokeo"), mkcase("d", "acxiom")};
    check(!caseload_validate(dupc).empty(), "duplicate case id is caught");

    Caseload noreason{mkcase("e", "spokeo")};
    noreason[0].outcome = Outcome::Indeterminate;
    check(!caseload_validate(noreason).empty(),
          "indeterminate without a reason is caught");

    Caseload stale{mkcase("f", "spokeo")};
    stale[0].outcome = Outcome::NotFound;
    stale[0].reason  = Reason::Blocked;
    check(!caseload_validate(stale).empty(),
          "a reason on a clean outcome is caught");

    Caseload unproven{mkcase("g", "spokeo")};
    unproven[0].status = Status::Removed;
    check(!caseload_validate(unproven).empty(),
          "removed without a provenance is caught");

    Caseload unverified{mkcase("h", "spokeo")};
    unverified[0].status = Status::Removed;
    unverified[0].provenance = Provenance::SelfVerified;
    check(!caseload_validate(unverified).empty(),
          "self-verified with no verification date is caught");

    Caseload backwards{mkcase("i", "spokeo")};
    backwards[0].first_seen   = "2026-05-01";
    backwards[0].last_attempt = "2026-01-01";
    check(!caseload_validate(backwards).empty(),
          "an attempt before the listing was found is caught");

    Caseload orphan{mkcase("j", "spokeo")};
    orphan[0].supersedes = "ghost";
    check(!caseload_validate(orphan).empty(),
          "superseding an unknown case is caught");

    Caseload badurl{mkcase("k", "spokeo")};
    badurl[0].url.clear();
    check(!caseload_validate(badurl).empty(), "an empty url is caught");

    for (const auto& p : caseload_validate(badurl))
        check(p.find("spokeo.example") == std::string::npos,
              "a validation problem never quotes the url");

    std::printf("\nexposure aggregation\n");
    Caseload exp{mkcase("x1", "spokeo"), mkcase("x2", "acxiom"),
                 mkcase("x3", "radaris")};
    exp[0].exposes = {Field::Name, Field::Phone, Field::Address, Field::Phone};
    exp[1].exposes = {Field::Name, Field::Phone};
    exp[2].exposes = {Field::Name};
    exp[2].status = Status::Removed;
    exp[2].provenance = Provenance::BrokerClaim;

    auto by = exposure_by_field(exp, false);
    check(!by.empty(), "aggregation returns something");
    check(by[0].field == Field::Name && by[0].count == 2,
          "a removed case is excluded from live exposure");
    check(by[1].field == Field::Phone && by[1].count == 2,
          "a field repeated within one case counts once");

    auto by_all = exposure_by_field(exp, true);
    check(by_all[0].count == 3, "including removed raises the count");

    std::printf("\ncaseload pump (round-trip fidelity)\n");
    const std::string cf = tmp_path("delr_selftest_cases.json");
    Caseload csrc{mkcase("p1", "spokeo"), mkcase("p2", "acxiom")};
    csrc[0].status = Status::Removed;
    csrc[0].provenance = Provenance::SelfVerified;
    csrc[0].outcome = Outcome::NotFound;
    csrc[0].last_verified = "2026-02-20";
    csrc[0].last_attempt = "2026-02-20";
    csrc[0].requested = "2026-01-20";
    csrc[0].exposes = {Field::Name, Field::Relatives, Field::Dob};
    csrc[0].note = "form wanted a photo id; used the email channel instead";
    csrc[1].outcome = Outcome::Indeterminate;
    csrc[1].reason = Reason::Captcha;
    csrc[1].consecutive_failures = 3;
    csrc[1].supersedes = "p1";

    check(caseload_save(cf, csrc), "save writes the caseload");
    std::string cerr;
    Caseload cback = caseload_load(cf, &cerr);
    check(cerr.empty(), "load reports no error");
    check(cback.size() == csrc.size(), "load returns the same count");

    bool same = cback.size() == csrc.size();
    for (std::size_t i = 0; same && i < csrc.size(); ++i) {
        const auto& a = csrc[i];
        const auto& b = cback[i];
        same = a.id == b.id && a.broker_id == b.broker_id && a.url == b.url &&
               a.status == b.status && a.provenance == b.provenance &&
               a.outcome == b.outcome && a.reason == b.reason &&
               a.first_seen == b.first_seen && a.requested == b.requested &&
               a.last_attempt == b.last_attempt &&
               a.last_verified == b.last_verified &&
               a.next_check == b.next_check &&
               a.consecutive_failures == b.consecutive_failures &&
               a.exposes == b.exposes && a.supersedes == b.supersedes &&
               a.note == b.note;
    }
    check(same, "every case field survives the round trip");
    check(caseload_validate(cback).empty(), "the reloaded caseload validates");

    std::string cerr2;
    Caseload cmissing = caseload_load(tmp_path("delr_no_cases.json"), &cerr2);
    check(cmissing.empty(), "an absent caseload file yields an empty caseload");
    check(cerr2.empty(), "an absent caseload file is not an error");

    std::remove(cf.c_str());

    // ── Intake: the paste-a-URL path ─────────────────────────────────────────
    // Everything between a pasted URL and a row in the caseload is decided
    // here, headless. The dialog only shows what these functions concluded, so
    // this is where the feature is actually tested.
    std::printf("\nurl checking\n");
    check(url_check("") == UrlProblem::Empty, "an empty paste is Empty, not an error");
    check(url_check("   \n") == UrlProblem::Empty, "whitespace only is Empty");
    check(url_check("https://spokeo.example/John-Smith") == UrlProblem::None,
          "a full https URL passes");
    check(url_check("spokeo.example/John-Smith") == UrlProblem::None,
          "a scheme-less paste passes -- people type the host, not the scheme");
    check(url_check("http://spokeo.example/x") == UrlProblem::None, "http passes");
    check(url_check("  https://spokeo.example/x  ") == UrlProblem::None,
          "surrounding whitespace is trimmed, not refused");
    check(url_check("https://spokeo.example/a b") == UrlProblem::Whitespace,
          "an embedded space is Whitespace -- two URLs pasted at once");
    check(url_check("file:///etc/passwd") == UrlProblem::BadScheme, "file: is refused");
    check(url_check("javascript:alert(1)") == UrlProblem::BadScheme,
          "javascript: is refused");
    check(url_check("mailto:privacy@spokeo.example") == UrlProblem::BadScheme,
          "mailto: is refused");
    check(url_check("https://") == UrlProblem::NoHost, "a scheme with no host is NoHost");
    check(url_check("https:spokeo.example/x") == UrlProblem::NoHost,
          "a scheme without // is a typo, not a guess");
    check(url_check("https://localhost/x") == UrlProblem::BadHost,
          "a dotless host is refused -- a listing lives on the public web");
    check(url_check("https://spokeo..example/x") == UrlProblem::BadHost,
          "a doubled dot is refused");
    check(url_check("https://spokeo.example:80x/x") == UrlProblem::BadHost,
          "a non-numeric port is refused");
    check(url_check("https://user@spokeo.example/x") == UrlProblem::HasUserinfo,
          "userinfo is refused rather than silently stripped");
    for (auto p : {UrlProblem::None, UrlProblem::Empty, UrlProblem::Whitespace,
                   UrlProblem::BadScheme, UrlProblem::NoHost, UrlProblem::BadHost,
                   UrlProblem::HasUserinfo})
        check(std::string(url_problem_name(p)) != "", "every url problem has a name");
    check(std::string(url_problem_text(UrlProblem::None)).empty(),
          "a clean URL has no complaint to show");
    check(std::string(url_problem_text(UrlProblem::BadScheme)).find("http") !=
          std::string::npos, "the bad-scheme message says what IS accepted");

    std::printf("\nurl normalising\n");
    check(url_normalize("spokeo.example/John-Smith") == "https://spokeo.example/John-Smith",
          "a scheme-less paste normalises to https");
    check(url_normalize("http://spokeo.example/x") == "http://spokeo.example/x",
          "an explicit http is never upgraded away -- we do not guess at where a request goes");
    check(url_normalize("HTTPS://Spokeo.Example/John-Smith") ==
          "https://spokeo.example/John-Smith",
          "scheme and host lower-case, path does not");
    check(url_normalize("https://spokeo.example/John-Smith#relatives") ==
          "https://spokeo.example/John-Smith",
          "the fragment is dropped -- it never reaches the server");
    check(url_normalize("https://spokeo.example/") == "https://spokeo.example",
          "a bare trailing slash is dropped");
    check(url_normalize("https://spokeo.example/p/?id=7&x=Y") ==
          "https://spokeo.example/p/?id=7&x=Y",
          "the query survives byte-for-byte -- broker ids live in it");
    check(url_normalize("https://spokeo.example:8443/x") == "https://spokeo.example:8443/x",
          "a non-default port is part of where the request goes");
    check(url_normalize("https://www.spokeo.example/x") == "https://www.spokeo.example/x",
          "www. is kept in the stored URL -- the stored URL has to fetch");
    check(url_normalize("file:///etc/passwd").empty(),
          "a URL that fails checking normalises to empty, never to a guess");

    std::printf("\nurl host\n");
    check(url_host("https://www.Spokeo.example/John-Smith") == "spokeo.example",
          "the display host drops www. and lower-cases");
    check(url_host("https://spokeo.example:8443/x") == "spokeo.example",
          "the display host drops the port");
    check(url_host("spokeo.example/x") == "spokeo.example",
          "the display host works on a scheme-less paste");
    check(url_host("").empty(), "no host in an empty string");
    check(url_host("https://spokeo.example/John-Smith/Tennessee").find('/') ==
          std::string::npos,
          "the host NEVER carries the path -- the path is the part with the name in it");

    std::printf("\nbroker matching\n");
    {
        Roster r;
        r.push_back(mk("spokeo", Method::Web));
        r.push_back(mk("radaris", Method::Email));
        Broker sub;                       // a sub-brand under a longer host
        sub.id = "spokeo-uk"; sub.name = "Spokeo UK";
        sub.site = "https://uk.spokeo.example"; sub.method = Method::Web;
        r.push_back(sub);
        Broker owner;                     // matched only by its opt-out URL
        owner.id = "peoplefind"; owner.name = "PeopleFind";
        owner.site = "https://corp.example"; owner.method = Method::Web;
        owner.opt_out_url = "https://peoplefind.example/optout";
        r.push_back(owner);

        const Broker* b = broker_for_url(r, "https://spokeo.example/John-Smith");
        check(b && b->id == "spokeo", "an exact host match finds the broker");
        b = broker_for_url(r, "https://www.spokeo.example/John-Smith");
        check(b && b->id == "spokeo", "www. matches the bare host");
        b = broker_for_url(r, "https://search.spokeo.example/x");
        check(b && b->id == "spokeo", "an unknown subdomain matches the parent");
        b = broker_for_url(r, "https://uk.spokeo.example/x");
        check(b && b->id == "spokeo-uk",
              "an exact match on a sub-brand beats a subdomain match on its parent");
        b = broker_for_url(r, "https://peoplefind.example/listing/7");
        check(b && b->id == "peoplefind", "the opt-out URL's host matches too");
        check(broker_for_url(r, "https://notspokeo.example/x") == nullptr,
              "a host that merely ENDS with a broker host does not match");
        check(broker_for_url(r, "https://unknown.example/x") == nullptr,
              "an unknown host is nullptr -- a normal answer, not an error");
        check(broker_for_url(r, "not a url") == nullptr, "a bad URL matches nothing");
    }

    std::printf("\ncase ids\n");
    {
        Caseload c;
        check(next_case_id(c, "spokeo", "2026-08-17") == "spokeo-20260817",
              "the first id of the day is broker + date");
        Case a = mkcase("spokeo-20260817", "spokeo");
        c.push_back(a);
        check(next_case_id(c, "spokeo", "2026-08-17") == "spokeo-20260817-2",
              "a taken id bumps a counter");
        Case b2 = mkcase("spokeo-20260817-2", "spokeo");
        c.push_back(b2);
        check(next_case_id(c, "spokeo", "2026-08-17") == "spokeo-20260817-3",
              "and keeps bumping");
        check(next_case_id(c, "Weird Broker!", "2026-08-17") == "weird-broker-20260817",
              "a broker id with junk in it is slugged, never passed through");
        check(next_case_id(c, "spokeo", "2026-08-17").find("John") == std::string::npos,
              "an id is minted from the broker and the date -- never from the URL");
    }

    std::printf("\nintake\n");
    {
        Roster r;
        r.push_back(mk("spokeo", Method::Web));
        Caseload c;

        IntakeReport rep = intake_inspect(r, c, "spokeo.example/John-Smith");
        check(rep.problem == UrlProblem::None, "a good paste has no problem");
        check(rep.ready(), "a good paste on a known host is ready to commit");
        check(rep.broker && rep.broker->id == "spokeo", "the report names the broker");
        check(rep.host == "spokeo.example", "the report carries the display host");
        check(rep.normalized == "https://spokeo.example/John-Smith",
              "the report carries the URL as it would be stored");
        check(!rep.duplicate() && !rep.relist, "nothing to collide with yet");

        IntakeReport unknown = intake_inspect(r, c, "https://elsewhere.example/x");
        check(!unknown.ready(), "an unmatched host is not ready -- the user must name the broker");
        check(unknown.problem == UrlProblem::None,
              "an unmatched host is not a URL problem; the URL is fine");

        Case k = intake_new_case(rep, c, "2026-08-17", {Field::Name, Field::Phone}, "found via search");
        check(k.id == "spokeo-20260817", "the new case carries a minted id");
        check(k.broker_id == "spokeo", "the new case is filed under the matched broker");
        check(k.url == rep.normalized, "the new case stores the normalised URL");
        check(k.status == Status::Found, "a pasted listing starts at Found");
        check(k.outcome == Outcome::Never,
              "outcome stays Never -- the user looked, WE have not fetched");
        check(k.provenance == Provenance::None, "nobody has claimed anything yet");
        check(k.first_seen == "2026-08-17", "first_seen is the day the user found it");
        check(k.next_check == "2026-08-17", "never verified, so it is due now");
        check(k.exposes.size() == 2, "the observed fields ride along");
        check(k.consecutive_failures == 0, "a fresh case has no failures");

        check(caseload_commit(c, k), "committing a good case succeeds");
        check(c.size() == 1, "the caseload grew by one");
        check(caseload_validate(c).empty(), "a case built by intake validates");
        check(log_ref(k).find("John") == std::string::npos,
              "the new case's log_ref carries no URL");

        check(!caseload_commit(c, k), "committing the same id twice is refused");
        check(c.size() == 1, "a refused commit changes nothing");

        // The duplicate paths.
        IntakeReport dup = intake_inspect(r, c, "https://spokeo.example/John-Smith");
        check(dup.duplicate(), "pasting a tracked listing again is a duplicate");
        check(!dup.ready(), "a duplicate is not ready to commit");
        check(dup.existing && dup.existing->id == "spokeo-20260817",
              "the report names the case already holding it");
        IntakeReport dup2 = intake_inspect(r, c, "http://WWW.Spokeo.example/John-Smith/");
        check(dup2.duplicate(),
              "the same listing pasted with www, http and a trailing slash is still a duplicate");
        IntakeReport other = intake_inspect(r, c, "https://spokeo.example/John-Smith-2");
        check(!other.duplicate(),
              "a different listing on the same broker is a different case -- a case is one LISTING");
        check(other.ready(), "and it is ready to commit");

        // The relist path: the record we believed was gone is back.
        c[0].status        = Status::Removed;
        c[0].provenance    = Provenance::SelfVerified;
        c[0].last_verified = "2026-08-17";
        c[0].last_attempt  = "2026-08-17";
        c[0].outcome       = Outcome::NotFound;
        check(caseload_validate(c).empty(), "the removed case is well-formed to start from");

        IntakeReport re = intake_inspect(r, c, "https://spokeo.example/John-Smith");
        check(re.relist, "pasting a REMOVED listing again is a relist, not a duplicate");
        check(!re.duplicate(), "and a relist is not blocked as a duplicate");
        check(re.ready(), "a relist is ready to commit");

        Case succ = intake_relist_case(re, c, "2026-08-17");
        check(succ.supersedes == "spokeo-20260817", "the successor names its predecessor");
        check(succ.id != succ.supersedes, "the successor is a NEW case, not an edit");
        check(succ.status == Status::Found, "the successor starts at Found");
        check(succ.provenance == Provenance::None,
              "the old proof does not transfer -- it was disproved by the relist");
        check(succ.outcome == Outcome::Listed, "we are here because the record was seen again");
        check(succ.next_check == "2026-08-17", "the successor comes due now, not on the old schedule");
        check(succ.exposes == c[0].exposes, "the old exposure list is a starting assumption");

        check(caseload_commit(c, succ), "committing the successor succeeds");
        check(c.size() == 2, "the caseload grew by one");
        check(c[0].status == Status::Relisted,
              "the predecessor is ended at Relisted in the SAME call -- both facts, both kept");
        check(caseload_validate(c).empty(), "the caseload validates after a relist");

        IntakeReport after = intake_inspect(r, c, "https://spokeo.example/John-Smith");
        check(after.existing && after.existing->id == succ.id,
              "the URL now resolves to the successor, not the ended case");

        // A commit that names a predecessor we don't have must change nothing.
        Case orphan = mkcase("orphan-1", "spokeo");
        orphan.supersedes = "no-such-case";
        const std::size_t before = c.size();
        check(!caseload_commit(c, orphan), "a successor to an unknown case is refused");
        check(c.size() == before, "and the caseload is untouched");

        Case nameless = mkcase("", "spokeo");
        check(!caseload_commit(c, nameless), "a case with no id is refused");
    }

    std::printf("\nintake survives the pump\n");
    {
        Roster r;
        r.push_back(mk("spokeo", Method::Web));
        Caseload c;
        IntakeReport rep = intake_inspect(r, c, "spokeo.example/p/?id=7&x=Y#frag");
        Case k = intake_new_case(rep, c, "2026-08-17", {Field::Phone}, "a note");
        check(caseload_commit(c, k), "committed");

        const std::string f = tmp_path("delr_intake_cases.json");
        check(caseload_save(f, c), "an intake-built caseload saves");
        std::string err;
        Caseload back = caseload_load(f, &err);
        check(err.empty() && back.size() == 1, "and loads back");
        check(back[0].url == k.url, "the URL survives the round trip, query and all");
        check(back[0].next_check == k.next_check, "the schedule survives");
        check(back[0].exposes == k.exposes, "the exposure list survives");
        check(caseload_validate(back).empty(), "and the reloaded caseload validates");
        std::remove(f.c_str());
    }



    std::printf("\nclean absences accumulate\n");
    {
        Case k = mkcase("spokeo-20260115", "spokeo");
        k = apply_check(k, Outcome::NotFound, Reason::None, "2026-03-01", 45);
        check(k.clean_absences == 1, "a clean absence counts");
        k = apply_check(k, Outcome::Indeterminate, Reason::Blocked, "2026-04-15", 3);
        check(k.clean_absences == 1, "a check we could not run neither advances nor breaks the streak");
        check(k.consecutive_failures == 1, "but it is a failure");
        k = apply_check(k, Outcome::NotFound, Reason::None, "2026-04-18", 45);
        check(k.clean_absences == 2, "the next clean absence continues the streak");
        check(k.consecutive_failures == 0, "and clears the failures");
        k = apply_check(k, Outcome::Listed, Reason::None, "2026-06-02", 45);
        check(k.clean_absences == 0, "one sighting wipes the absence streak out");
    }

    std::printf("\nwhen a record is believed gone\n");
    {
        Case k = mkcase("spokeo-20260115", "spokeo");
        check(promotion_for(k) == Promotion::None, "a fresh case is not going anywhere");

        k = apply_check(k, Outcome::NotFound, Reason::None, "2026-03-01", 45);
        check(promotion_for(k) == Promotion::None, "one clean absence is an event, not a pattern");
        k = apply_check(k, Outcome::NotFound, Reason::None, "2026-04-15", 45);
        check(promotion_for(k) == Promotion::Removed, "two is a pattern");

        const Case done = apply_promotion(k);
        check(done.status == Status::Removed, "the promotion moves the status");
        check(done.provenance == Provenance::SelfVerified, "and records that WE are the ones who looked");
        check(done.outcome == Outcome::NotFound, "what we saw is untouched by what we concluded");
        Caseload one{done};
        check(caseload_validate(one).empty(), "and a promoted case validates");

        // A claim lowers the bar by one, and is overwritten when we agree.
        Case claimed = mkcase("acme-20260115", "acme");
        claimed.provenance = Provenance::BrokerClaim;
        claimed = apply_check(claimed, Outcome::NotFound, Reason::None, "2026-03-01", 45);
        check(promotion_for(claimed) == Promotion::Removed,
              "a broker's claim plus our own clean fetch is two sources");
        check(apply_promotion(claimed).provenance == Provenance::SelfVerified,
              "and our fetch outranks the claim it agrees with");

        PromotionRule strict; strict.claim_counts_as_one = false;
        check(promotion_for(claimed, strict) == Promotion::None, "unless the rule refuses to count claims");
        PromotionRule three; three.clean_absences_required = 3;
        check(promotion_for(k, three) == Promotion::None, "a stricter rule needs a longer streak");
        PromotionRule zero; zero.clean_absences_required = 0;
        check(promotion_for(mkcase("x", "y"), zero) == Promotion::None,
              "and no rule promotes a case nothing was ever seen on");

        // The last look has to be the clean one.
        Case back = apply_check(k, Outcome::Listed, Reason::None, "2026-06-02", 45);
        check(promotion_for(back) == Promotion::None, "a sighting after the streak stops the promotion");

        // A blocked fetch is not an absence.
        Case blocked = mkcase("acme-20260201", "acme");
        blocked = apply_check(blocked, Outcome::Indeterminate, Reason::UrlDead, "2026-03-01", 3);
        blocked = apply_check(blocked, Outcome::Indeterminate, Reason::UrlDead, "2026-03-04", 3);
        check(promotion_for(blocked) == Promotion::None,
              "two dead URLs are not two clean absences -- a retired slug is not a removal");
    }

    std::printf("\na page the user pasted\n");
    {
        const Case k = mkcase("spokeo-20260115", "spokeo");
        const Case one = apply_pasted(k, PageVerdict::Absent, "2026-03-01", 45);
        check(one.outcome == Outcome::NotFound && one.clean_absences == 1 &&
                  one.pasted_absences == 1 && one.last_verified == "2026-03-01" &&
                  one.next_check == "2026-04-15",
              "a pasted absence is a look, and is counted as a pasted one");
        check(promotion_for(one) == Promotion::None, "one of them closes nothing");

        const Case again = apply_pasted(one, PageVerdict::Absent, "2026-03-01", 45);
        check(again.clean_absences == 1 && promotion_for(again) == Promotion::None,
              "pasting it twice in a day is still one look");
        check(apply_pasted(one, PageVerdict::Absent, "2026-02-01", 45).clean_absences == 1,
              "and so is pasting it with the clock set back");

        const Case two = apply_pasted(one, PageVerdict::Absent, "2026-03-02", 45);
        const Case done = apply_promotion(two);
        check(done.status == Status::Removed &&
                  done.provenance == Provenance::PagePasted,
              "two on different days close the case, marked page-pasted");
        check(caseload_validate(Caseload{done}).empty(), "and it validates");

        const Case mixed = apply_check(one, Outcome::NotFound, Reason::None,
                                       "2026-04-15", 45);
        check(apply_promotion(mixed).provenance == Provenance::PagePasted,
              "a streak with one paste in it is not self-verified");

        Case claimed = k;
        claimed.provenance = Provenance::BrokerClaim;
        claimed = apply_pasted(claimed, PageVerdict::Absent, "2026-03-01", 45);
        check(promotion_for(claimed) == Promotion::None,
              "a broker's claim does not stand in for a second look at a paste");
        claimed = apply_pasted(claimed, PageVerdict::Absent, "2026-03-02", 45);
        check(promotion_for(claimed) == Promotion::Removed, "a second look does");

        const Case seen = apply_pasted(one, PageVerdict::Present, "2026-03-02", 45);
        check(seen.outcome == Outcome::Listed && seen.clean_absences == 0 &&
                  seen.pasted_absences == 0,
              "a pasted sighting wipes both counts");
        check(promotion_for(apply_pasted(done, PageVerdict::Present,
                                         "2026-06-01", 45)) == Promotion::Returned,
              "and one on a removed case says it is back");

        bool others_ignored = true;
        for (PageVerdict v : {PageVerdict::NeedleAbsent, PageVerdict::NoRule,
                              PageVerdict::NoNeedles, PageVerdict::Unfingerprinted,
                              PageVerdict::Ambiguous, PageVerdict::Silent,
                              PageVerdict::Empty, PageVerdict::FunnelOnly}) {
            const Case n = apply_pasted(k, v, "2026-03-01", 45);
            if (pasted_verdict_counts(v) || n.outcome != Outcome::Never ||
                !n.last_attempt.empty() || n.clean_absences != 0)
                others_ignored = false;
        }
        check(others_ignored,
              "nothing else counts -- least of all the right site without your "
              "details on it, which a paste cannot tell from the wrong page");

        Case walled = k;
        walled.consecutive_failures = 3;
        check(apply_pasted(walled, PageVerdict::Absent, "2026-03-01", 45)
                      .consecutive_failures == 3,
              "a paste does not say our own fetches work");
        check(apply_pasted(k, PageVerdict::Absent, "not a date", 45).outcome ==
                  Outcome::Never,
              "and without a date nothing is recorded");

        const std::string f = tmp_path("delr_pasted_cases.json");
        check(caseload_save(f, Caseload{done}), "a page-pasted case saves");
        const Caseload back = caseload_load(f);
        check(back.size() == 1 && back[0].pasted_absences == 2 &&
                  back[0].provenance == Provenance::PagePasted,
              "and comes back with its count and its provenance");
        std::filesystem::remove(f);

        Case bad = one;
        bad.pasted_absences = 2;
        check(!caseload_validate(Caseload{bad}).empty(),
              "more pasted absences than absences is caught");

        // The history.
        Entry e = entry_pasted(one, "2026-03-01");
        e.seq = 1;
        check(e.kind == Kind::Pasted && e.outcome == Outcome::NotFound &&
                  journal_validate(Journal{e}).empty(),
              "the journal has its own row for a paste");
        check(kind_from(kind_name(Kind::Pasted)) == Kind::Pasted,
              "whose name round-trips");
        const Tally t = journal_tally(Journal{e});
        check(t.pasted == 1 && t.checked == 0 && t.clean == 0,
              "and it is not counted as a visit to the broker");
        Entry hollow = e;
        hollow.outcome = Outcome::Indeterminate;
        check(!journal_validate(Journal{hollow}).empty(),
              "a pasted row without an answer is caught");

        Entry wall = entry_checked(
            apply_check(k, Outcome::Indeterminate, Reason::ClientBlocked,
                        "2026-02-01", 45), "2026-02-01");
        wall.seq = 1;
        e.seq = 2;
        check(journal_walled_since(Journal{wall, e}, k.id) == "2026-02-01",
              "a paste does not bring down a wall");
        Entry still = entry_pasted(seen, "2026-03-02");
        still.seq = 3;
        const Entry* hit = journal_checked_after(Journal{wall, e, still}, k.id,
                                                 "2026-02-15", Outcome::Listed);
        check(hit && hit->seq == 3,
              "and a pasted sighting can contradict a broker's claim");
    }

    std::printf("\nwhen the record comes back\n");
    {
        Case k = mkcase("spokeo-20260115", "spokeo");
        k = apply_check(k, Outcome::NotFound, Reason::None, "2026-03-01", 45);
        k = apply_check(k, Outcome::NotFound, Reason::None, "2026-04-15", 45);
        k = apply_promotion(k);
        check(promotion_for(k) == Promotion::None, "a removed case that stays gone stays put");

        Case seen = apply_check(k, Outcome::Listed, Reason::None, "2026-06-01", 45);
        check(promotion_for(seen) == Promotion::Returned, "a removed case fetched Listed has returned");

        Case terminal = seen; terminal.status = Status::Abandoned;
        check(promotion_for(terminal) == Promotion::None, "an abandoned case is a decision already made");
        terminal.status = Status::Relisted;
        check(promotion_for(terminal) == Promotion::None, "and a relisted one has a successor telling the story");
    }

    std::printf("\nthe return, recorded\n");
    {
        Case k = mkcase("spokeo-20260115", "spokeo");
        k = apply_check(k, Outcome::NotFound, Reason::None, "2026-03-01", 45);
        k = apply_check(k, Outcome::NotFound, Reason::None, "2026-04-15", 45);
        k = apply_promotion(k);
        k = apply_check(k, Outcome::Listed, Reason::None, "2026-06-01", 45);

        Caseload c{k};
        std::string fresh_id;
        check(!caseload_record_return(c, "not-a-case", "2026-06-01", 45, &fresh_id),
              "an unknown id is refused");
        check(c.size() == 1, "and nothing was written");

        check(caseload_record_return(c, k.id, "2026-06-01", 45, &fresh_id), "the return is recorded");
        check(c.size() == 2, "as a second case, not an edit of the first");
        check(c[0].status == Status::Relisted, "the predecessor ends at relisted");
        check(c[1].supersedes == k.id, "and the successor names it");
        check(c[1].id == fresh_id && !fresh_id.empty(), "the new id comes back to the caller");
        check(c[1].status == Status::Found, "the successor starts over");
        check(c[1].provenance == Provenance::None, "the old proof does not transfer");
        check(c[1].outcome == Outcome::Listed, "our own fetch saw it there");
        check(c[1].last_verified == "2026-06-01", "and that IS a clean verification, unlike a pasted sighting");
        check(c[1].clean_absences == 0, "the absence streak does not survive the return");
        check(c[1].next_check == "2026-07-16", "the successor goes back on the normal rhythm");
        check(c[1].exposes == k.exposes, "the exposure list carries forward as a starting assumption");
        check(caseload_validate(c).empty(), "and the caseload still validates");

        check(!caseload_record_return(c, c[1].id, "2026-06-01", 45), "a live case has not returned from anything");

        const std::string f = tmp_path("delr_return_cases.json");
        check(caseload_save(f, c), "the relist pair saves");
        std::string err;
        Caseload load = caseload_load(f, &err);
        check(err.empty() && load.size() == 2, "and loads back");
        check(load[0].status == Status::Relisted && load[1].supersedes == load[0].id,
              "with the history intact");
        std::remove(f.c_str());
    }

    std::printf("\nabsence streak survives the pump\n");
    {
        Caseload c{mkcase("spokeo-20260115", "spokeo")};
        c[0].clean_absences = 3;
        const std::string f = tmp_path("delr_absence_cases.json");
        check(caseload_save(f, c), "saved");
        std::string err;
        Caseload back = caseload_load(f, &err);
        check(err.empty() && back.size() == 1 && back[0].clean_absences == 3,
              "the absence streak round-trips");
        c[0].clean_absences = -1;
        check(caseload_validate(c).size() == 1, "a negative streak is caught");
        std::remove(f.c_str());
    }

    std::printf("\naddress kinds\n");
    check(addr_kind("203.0.113.9")     == AddrKind::Public,    "a routable v4 is public");
    check(addr_kind("10.7.0.2")        == AddrKind::Private,   "10/8 is private");
    check(addr_kind("172.16.0.1")      == AddrKind::Private,   "172.16/12 is private");
    check(addr_kind("172.32.0.1")      == AddrKind::Public,    "172.32 is outside 172.16/12");
    check(addr_kind("192.168.1.1")     == AddrKind::Private,   "192.168/16 is private");
    check(addr_kind("100.64.0.1")      == AddrKind::Private,   "CGNAT is not a public identity");
    check(addr_kind("127.0.0.1")       == AddrKind::Loopback,  "127/8 is loopback");
    check(addr_kind("169.254.1.1")     == AddrKind::LinkLocal, "169.254/16 is link-local");
    check(addr_kind("0.0.0.0")         == AddrKind::Invalid,   "0.0.0.0 is not a host");
    check(addr_kind("239.1.1.1")       == AddrKind::Invalid,   "multicast is not a unicast host");
    check(addr_kind("010.1.1.1")       == AddrKind::Invalid,   "a leading zero is refused, not guessed");
    check(addr_kind("1.2.3")           == AddrKind::Invalid,   "three octets is not an address");
    check(addr_kind("1.2.3.256")       == AddrKind::Invalid,   "an octet over 255 is refused");
    check(addr_kind("1.2.3.4.5")       == AddrKind::Invalid,   "five octets is refused");
    check(addr_kind("")                == AddrKind::Invalid,   "empty is invalid");
    check(addr_kind("  203.0.113.9  ") == AddrKind::Public,    "surrounding whitespace survives");

    check(addr_kind("2001:db8::1")  == AddrKind::Public,    "a routable v6 is public");
    check(addr_kind("::1")          == AddrKind::Loopback,  "::1 is loopback");
    check(addr_kind("fd00::1")      == AddrKind::Private,   "fc00::/7 is private");
    check(addr_kind("fe80::1")      == AddrKind::LinkLocal, "fe80::/10 is link-local");
    check(addr_kind("ff02::1")      == AddrKind::Invalid,   "v6 multicast is not a host");
    check(addr_kind("::")           == AddrKind::Invalid,   ":: is not a host");
    check(addr_kind("gggg::1")      == AddrKind::Invalid,   "non-hex is refused");
    check(addr_kind("1:2:3:4:5:6:7:8:9") == AddrKind::Invalid, "nine groups is refused");
    check(addr_kind("1:2:3:4:5:6:7")     == AddrKind::Invalid, "seven groups without :: is refused");
    check(addr_kind("2001::db8::1")      == AddrKind::Invalid, "two :: is ambiguous, so refused");
    check(addr_kind("2001:db8::1:")      == AddrKind::Invalid, "a trailing colon is refused");
    check(addr_kind("::ffff:203.0.113.9") == AddrKind::Public, "a v4-mapped address takes the v4 kind");
    check(addr_kind("::ffff:10.7.0.2")    == AddrKind::Private, "and a private one stays private");

    std::printf("\naddress comparison\n");
    check(addr_canonical("2001:db8::1") == addr_canonical("2001:0db8:0000:0000:0000:0000:0000:0001"),
          "short and long v6 forms canonicalise the same");
    check(addr_same("2001:DB8::1", "2001:db8:0:0:0:0:0:1"), "case and zero-compression do not matter");
    check(addr_same("::ffff:203.0.113.9", "203.0.113.9"), "a v4-mapped address is that v4 address");
    check(addr_same("203.0.113.9", "203.0.113.9"), "an address equals itself");
    check(!addr_same("203.0.113.9", "203.0.113.10"), "a different address is different");
    check(!addr_same("garbage", "garbage"), "two unreadable strings are not a match");
    check(!addr_same("", ""), "and neither are two empty ones");
    check(addr_canonical("nonsense").empty(), "an unreadable address has no comparison form");

    std::printf("\ndns mode round-trip\n");
    for (auto m : {DnsMode::Unset, DnsMode::System, DnsMode::SystemVerified,
                   DnsMode::Pinned, DnsMode::Proxied})
        check(dns_mode_from(dns_mode_name(m)) == m,
              std::string("dns mode '") + dns_mode_name(m) + "' survives name->from");
    check(dns_mode_from("whatever") == DnsMode::Unset, "an unrecognised mode reads as unset, not as system");
    // The one that matters most in the file: a hand-edited "system" must not
    // find its way into the permissive mode by any generosity of the reader.
    check(dns_mode_from("system") == DnsMode::System,
          "a hand-edited 'system' stays the refused value and does not upgrade itself");
    check(dns_mode_from("system-verified") != DnsMode::System,
          "and the checked mode is a different value, not a spelling of it");
    check(dns_mode_from("systemverified") == DnsMode::Unset &&
              dns_mode_from("system verified") == DnsMode::Unset &&
              dns_mode_from("system_verified") == DnsMode::Unset,
          "no near-spelling of it resolves -- unknown means unset means refused");
    check(dns_mode_from("  SYSTEM-VERIFIED \n") == DnsMode::SystemVerified,
          "case and whitespace are still forgiven, as everywhere else here");

    std::printf("\negress policy validation\n");
    check(egress_policy_validate(mkpolicy()).empty(), "a workable policy reports no problems");
    {
        EgressPolicy p = mkpolicy(); p.interface_name.clear();
        check(egress_policy_validate(p).size() == 1, "no interface is caught");

        p = mkpolicy(); p.dns = DnsMode::System;
        check(!egress_policy_validate(p).empty(), "the system resolver is a policy error, not an option");

        p = mkpolicy(); p.dns = DnsMode::Pinned;
        check(!egress_policy_validate(p).empty(), "pinned with no resolver is caught");
        p.resolver = "10.7.0.1";
        check(egress_policy_validate(p).empty(), "pinned with a resolver is clean");

        p = mkpolicy(); p.accepted_exits.push_back(p.naked_exit);
        check(!egress_policy_validate(p).empty(), "our own address on the accepted list is caught");

        p = mkpolicy(); p.accepted_exits = {"192.168.1.5"};
        check(!egress_policy_validate(p).empty(), "a private accepted exit is caught");

        p = mkpolicy(); p.accepted_exits.clear(); p.naked_exit.clear();
        check(!egress_policy_validate(p).empty(), "nothing to compare against is caught");

        p = mkpolicy(); p.preflight_ttl_s = 0;
        check(!egress_policy_validate(p).empty(), "a zero preflight lifetime is caught");

        // ── s9 ───────────────────────────────────────────────────────────────
        p = mkpolicy(); p.dns = DnsMode::SystemVerified;
        check(!egress_policy_validate(p).empty(),
              "system-verified with no recorded no-tunnel resolver is caught -- "
              "without it the mode is 'system' with a better name");
        p.naked_resolvers = {"198.51.100.60"};
        check(egress_policy_validate(p).empty(),
              "and with one recorded it is a clean policy");

        p = mkpolicy(); p.naked_resolvers = {"192.168.1.1"};
        check(!egress_policy_validate(p).empty(),
              "a private recorded resolver is caught -- a resolver on the local "
              "network is this computer's own by another name");
        check(!naked_resolver_known(p),
              "and it does not count as a baseline");
        p.naked_resolvers.push_back("198.51.100.60");
        check(naked_resolver_known(p),
              "one usable entry beside a bad one is still a baseline");
        check(!egress_policy_validate(p).empty(),
              "and the bad entry is still reported, per entry, so it can be removed");

        p = mkpolicy(); p.echo_url.clear();
        check(!egress_policy_validate(p).empty(), "an empty address-check endpoint is caught");
        p = mkpolicy(); p.echo_url = "javascript:alert(1)";
        check(!egress_policy_validate(p).empty(), "and one that is not a url we would touch");
        p = mkpolicy(); p.canary_url.clear();
        check(!egress_policy_validate(p).empty(), "an empty lookup-check endpoint is caught");
        p = mkpolicy(); p.canary_url = "file:///etc/passwd";
        check(!egress_policy_validate(p).empty(), "and so is a scheme we would not fetch");
    }

    std::printf("\negress: the clear case\n");
    check(egress_check(mkpolicy(), mkobs(), kNow) == Verdict::Pass, "a good policy and a good observation pass");
    check(egress_may_fetch(mkpolicy(), mkobs(), kNow), "and the fetch is allowed");
    check(verdict_clear(Verdict::Pass), "only Pass is clear");
    check(!verdict_clear(Verdict::Stale), "stale is not clear");

    std::printf("\negress fails closed\n");
    check(egress_check(EgressPolicy{}, EgressObservation{}, kNow) == Verdict::Unconfigured,
          "an empty policy refuses");
    check(egress_check(mkpolicy(), EgressObservation{}, kNow) == Verdict::NoInterface,
          "an empty observation refuses");
    check(!egress_may_fetch(EgressPolicy{}, EgressObservation{}, 0), "and nothing may leave");
    {
        // A policy error outranks a perfect observation: no preflight can clear it.
        EgressPolicy p = mkpolicy(); p.dns = DnsMode::Unset;
        check(egress_check(p, mkobs(), kNow) == Verdict::DnsUnset, "an unset resolver refuses a perfect tunnel");
        p.dns = DnsMode::System;
        check(egress_check(p, mkobs(), kNow) == Verdict::DnsSystem, "and so does the system resolver");
        p = mkpolicy(); p.dns = DnsMode::Pinned;
        check(egress_check(p, mkobs(), kNow) == Verdict::ResolverMissing, "pinned with no resolver refuses");
        p = mkpolicy(); p.interface_name = "   ";
        check(egress_check(p, mkobs(), kNow) == Verdict::Unconfigured, "a whitespace interface name is no name");
        p = mkpolicy(); p.accepted_exits.clear(); p.naked_exit.clear();
        check(egress_check(p, mkobs(), kNow) == Verdict::ExitUnpinned,
              "with nothing to compare against, the preflight cannot answer and we refuse");

        // ── s9: the mode that is its own evidence ────────────────────────────
        p = mkpolicy(); p.dns = DnsMode::SystemVerified; p.proxy.clear();
        check(egress_check(p, mkobs(), kNow) == Verdict::ResolverBaselineMissing,
              "system-verified refuses a PERFECT tunnel while the resolver "
              "baseline is missing -- the canary is the whole of this mode's "
              "guarantee and it cannot recognise a leak it has never seen");
        p.naked_resolvers = {"192.168.1.1"};
        check(egress_check(p, mkobs(), kNow) == Verdict::ResolverBaselineMissing,
              "and an unusable baseline is not a baseline");
        p.naked_resolvers = {"198.51.100.60"};
        check(egress_check(p, mkobs(), kNow) == Verdict::Pass,
              "with one recorded, the mode passes on a tunnel that passes");
        // The proxy is not required here and its absence must not be borrowed
        // from the mode next door.
        check(p.proxy.empty(), "and it needed no proxy to do it");

        p = mkpolicy(); p.canary_url.clear();
        check(egress_check(p, mkobs(), kNow) == Verdict::CanaryDisabled,
              "an emptied lookup-check endpoint refuses in every mode, and says "
              "which box rather than blaming the preflight");
        p = mkpolicy(); p.echo_url.clear();
        check(egress_check(p, mkobs(), kNow) == Verdict::Pass,
              "the echo endpoint gets no matching policy verdict on purpose -- "
              "an empty one lands as ExitUnobserved when the preflight runs, "
              "and the echo is never the guarantee for any mode");
    }

    std::printf("\negress: can anything leave off-tunnel\n");
    {
        EgressObservation o = mkobs(); o.interface_present = false;
        check(egress_check(mkpolicy(), o, kNow) == Verdict::NoInterface, "a missing interface refuses");
        o = mkobs(); o.interface_up = false;
        check(egress_check(mkpolicy(), o, kNow) == Verdict::InterfaceDown, "a down interface refuses");
        o = mkobs(); o.bound = false;
        check(egress_check(mkpolicy(), o, kNow) == Verdict::NotBound,
              "an unbound socket refuses even with a healthy tunnel");
        o = mkobs(); o.bound_address = "192.168.1.20";
        check(egress_check(mkpolicy(), o, kNow) == Verdict::BindMismatch, "bound to the wrong address refuses");
        o = mkobs(); o.bound_address.clear();
        check(egress_check(mkpolicy(), o, kNow) == Verdict::BindMismatch, "bound to nothing in particular refuses");
        o = mkobs(); o.v6_default_offtunnel = true;
        check(egress_check(mkpolicy(), o, kNow) == Verdict::V6OffTunnel,
              "a v6 route around the tunnel refuses while the tunnel looks healthy");
        // The bind is judged before the far end: a dead tunnel we never bound to
        // reports the bind, because that is the thing that would have leaked.
        o = mkobs(); o.bound = false; o.observed_exit = mkpolicy().naked_exit;
        check(egress_check(mkpolicy(), o, kNow) == Verdict::NotBound, "the bind is reported before the exit");
    }

    std::printf("\negress: freshness\n");
    {
        EgressObservation o = mkobs();
        check(egress_check(mkpolicy(), o, 1000 + 300) == Verdict::Pass, "an observation exactly at the ttl still passes");
        check(egress_check(mkpolicy(), o, 1000 + 301) == Verdict::Stale, "one second past it does not");
        check(egress_check(mkpolicy(), o, 999) == Verdict::Stale, "an observation from the future is not evidence");
        o.observed_at_s = 0;
        check(egress_check(mkpolicy(), o, kNow) == Verdict::Stale, "a preflight that never ran reads as stale");
    }

    std::printf("\negress: is this the tunnel I meant\n");
    {
        EgressObservation o = mkobs(); o.observed_exit.clear();
        check(egress_check(mkpolicy(), o, kNow) == Verdict::ExitUnobserved, "no reported exit refuses");
        o = mkobs(); o.observed_exit = "not-an-address";
        check(egress_check(mkpolicy(), o, kNow) == Verdict::ExitUnobserved, "an unreadable exit is no exit");
        o = mkobs(); o.observed_exit = "192.168.1.30";
        check(egress_check(mkpolicy(), o, kNow) == Verdict::ExitPrivate, "a private exit means something intercepted us");
        o = mkobs(); o.observed_exit = "127.0.0.1";
        check(egress_check(mkpolicy(), o, kNow) == Verdict::ExitPrivate, "and so does a loopback one");
        o = mkobs(); o.observed_exit = "198.51.100.7";
        check(egress_check(mkpolicy(), o, kNow) == Verdict::ExitNaked, "our own address is the refusal this file exists for");
        o = mkobs(); o.observed_exit = "203.0.113.99";
        check(egress_check(mkpolicy(), o, kNow) == Verdict::ExitUnexpected, "an unrecognised exit refuses");

        // Naked outranks the accepted list, so a bad "trust this exit" click
        // cannot whitelist the one address the policy exists to refuse.
        EgressPolicy p = mkpolicy(); p.accepted_exits.push_back(p.naked_exit);
        o = mkobs(); o.observed_exit = p.naked_exit;
        check(egress_check(p, o, kNow) == Verdict::ExitNaked, "our own address is refused even if it is on the list");

        // Several exits accepted: a provider rotating nodes is normal.
        p = mkpolicy(); p.accepted_exits = {"203.0.113.9", "203.0.113.20"};
        o = mkobs(); o.observed_exit = "203.0.113.20";
        check(egress_check(p, o, kNow) == Verdict::Pass, "a second accepted exit passes");

        // No accepted list, naked known: public-and-not-us is the whole test.
        p = mkpolicy(); p.accepted_exits.clear();
        o = mkobs(); o.observed_exit = "203.0.113.99";
        check(egress_check(p, o, kNow) == Verdict::Pass, "with no list, any public address that is not ours passes");
        o.observed_exit = p.naked_exit;
        check(egress_check(p, o, kNow) == Verdict::ExitNaked, "but ours still refuses");
    }

    std::printf("\negress: did the lookup go with it\n");
    {
        EgressObservation o = mkobs(); o.canary = Canary::NotRun;
        check(egress_check(mkpolicy(), o, kNow) == Verdict::CanaryNotRun, "an untested lookup path refuses");
        o.canary = Canary::Failed;
        check(egress_check(mkpolicy(), o, kNow) == Verdict::CanaryFailed, "an inconclusive canary is not evidence of safety");
        o.canary = Canary::Leaked;
        check(egress_check(mkpolicy(), o, kNow) == Verdict::CanaryLeaked, "a leaking canary refuses");

        EgressPolicy p = mkpolicy(); p.dns = DnsMode::Pinned; p.resolver = "10.7.0.1";
        o = mkobs(); o.observed_resolver = "10.7.0.1";
        check(egress_check(p, o, kNow) == Verdict::Pass, "the pinned resolver answering passes");
        o.observed_resolver = "192.168.1.1";
        check(egress_check(p, o, kNow) == Verdict::ResolverMismatch, "a different resolver answering refuses");
        o.observed_resolver.clear();
        check(egress_check(p, o, kNow) == Verdict::ResolverMismatch, "and so does no resolver at all");
        // Under Proxied the resolver is the proxy's business; demanding an
        // address there would ask the observer to invent one.
        check(egress_check(mkpolicy(), o, kNow) == Verdict::Pass, "proxied lookups need no resolver address");
    }

    std::printf("\negress verdicts are nameable and say nothing\n");
    for (auto v : {Verdict::Pass, Verdict::Unconfigured, Verdict::DnsUnset, Verdict::DnsSystem,
                   Verdict::ResolverMissing, Verdict::ExitUnpinned, Verdict::NoInterface,
                   Verdict::InterfaceDown, Verdict::NotBound, Verdict::BindMismatch,
                   Verdict::V6OffTunnel, Verdict::Stale, Verdict::ExitUnobserved,
                   Verdict::ExitPrivate, Verdict::ExitNaked, Verdict::ExitUnexpected,
                   Verdict::CanaryNotRun, Verdict::CanaryFailed, Verdict::CanaryLeaked,
                   Verdict::ResolverMismatch, Verdict::ResolverBaselineMissing,
                   Verdict::CanaryDisabled}) {
        const std::string name = verdict_name(v), text = verdict_text(v);
        check(!name.empty() && !text.empty(), std::string("verdict '") + name + "' has a name and a sentence");
        check(text.find('.') != std::string::npos, std::string("verdict '") + name + "' text is a sentence");
    }
    {
        // The refusal a user screenshots must not carry their address.
        const EgressPolicy p = mkpolicy();
        bool leaks = false;
        for (auto v : {Verdict::ExitNaked, Verdict::ExitUnexpected, Verdict::ResolverMismatch}) {
            const std::string t = verdict_text(v);
            if (t.find(p.naked_exit) != std::string::npos ||
                t.find(p.accepted_exits[0]) != std::string::npos) leaks = true;
        }
        check(!leaks, "no verdict sentence contains an address");

        const std::string ref = egress_log_ref(p, Verdict::ExitNaked);
        check(ref == "egress:wg0/exit-naked", "the log ref names the interface and the verdict");
        check(ref.find(p.naked_exit) == std::string::npos, "and carries no address");
        check(egress_log_ref(EgressPolicy{}, Verdict::Unconfigured) == "egress:-/unconfigured",
              "an unnamed interface still logs safely");
    }

    std::printf("\negress refusal on a case\n");
    {
        Case k = mkcase("spokeo-20260115", "spokeo");
        k.consecutive_failures = 2;
        k.last_verified = "2026-02-01";
        const Case n = apply_egress_refusal(k, "2026-03-01");
        check(n.outcome == Outcome::Indeterminate, "a refusal records indeterminate, never not-found");
        check(n.reason == Reason::NoTunnel, "with the reason that has been waiting for a producer");
        check(n.consecutive_failures == 2, "the listing's failure streak does not move: this was our fault");
        check(n.last_attempt == "2026-03-01", "we did try, so the attempt date moves");
        check(n.last_verified == "2026-02-01", "but nothing was verified");
        check(n.next_check == "2026-03-02", "and it comes back tomorrow, not in 45 days");
        check(n.status == k.status, "a refusal is not a judgment about the listing");
        check(apply_egress_refusal(k, "2026-03-01", 0).next_check == "2026-03-02",
              "a retry of zero days still comes back, tomorrow");
        check(apply_egress_refusal(k, "2026-03-01", 7).next_check == "2026-03-08", "a longer retry is honoured");
    }

    std::printf("\negress policy pump (round-trip fidelity)\n");
    {
        const std::string f = tmp_path("delr_selftest_egress.json");

        EgressPolicy p = mkpolicy();
        p.accepted_exits.push_back("203.0.113.44");   // providers rotate exits
        p.naked_resolvers = {"198.51.100.60", "198.51.100.61"};   // and pool their resolvers
        p.tunnel_devs = {"surfshark_ipv6"};   // and split a tunnel across devices
        p.preflight_ttl_s = 120;
        check(egress_policy_save(f, p), "a policy saves");

        std::string perr;
        const EgressPolicy back = egress_policy_load(f, &perr);
        check(perr.empty(), "and loads without complaint");
        check(back.interface_name == p.interface_name, "the interface survives");
        check(back.accepted_exits == p.accepted_exits,
              "the whole exit LIST survives, in order -- a policy that lost the "
              "second exit would refuse the app the next time the provider rotated");
        check(back.naked_exit == p.naked_exit, "the baseline survives");
        check(back.naked_device == p.naked_device,
              "and so does what it was recorded ON -- without it the setup path "
              "cannot tell a tunnel that is up from one that is not, and the box "
              "goes back to empty on every launch");
        check(back.naked_resolvers == p.naked_resolvers,
              "and so does the whole resolver LIST -- a policy that dropped the "
              "second entry would wave a leak through the sibling resolver while "
              "reporting itself verified");
        check(back.tunnel_devs == p.tunnel_devs,
              "the tunnel's other devices survive -- losing them re-refuses a "
              "split tunnel with V6OffTunnel, which is the bug this fixed");
        check(back.echo_url == p.echo_url && back.canary_url == p.canary_url,
              "the preflight endpoints survive, which is what they became "
              "settings for");
        check(back.dns == p.dns, "the dns mode survives");
        check(back.proxy == p.proxy, "the proxy survives with its 'h' intact");
        check(back.preflight_ttl_s == p.preflight_ttl_s, "and so does the ttl");
        check(egress_policy_validate(back).empty(),
              "and what comes back off disk still passes validation");
        check(egress_check(back, mkobs(), kNow) == Verdict::Pass,
              "and still passes the check it passed before it was written");

        // The file is 0600, and the reason is that it contains naked_exit.
        std::error_code pec;
        const auto perms = std::filesystem::status(f, pec).permissions();
        check(!pec && (perms & (std::filesystem::perms::group_all |
                                std::filesystem::perms::others_all)) ==
                          std::filesystem::perms::none,
              "the policy file is readable by nobody but its owner -- it holds "
              "this machine's home address");

        // Fidelity includes the values we refuse. A hand-edited 'system' must
        // arrive as System and be refused BY NAME, not sanitised into Unset and
        // refused for the wrong reason.
        const std::string sysf = tmp_path("delr_selftest_egress_system.json");
        { std::ofstream o(sysf);
          o << R"({"version":1,"egress":{"interface":"wg0","dns":"system"}})"; }
        const EgressPolicy sysp = egress_policy_load(sysf);
        check(sysp.echo_url == EgressPolicy{}.echo_url &&
                  sysp.canary_url == EgressPolicy{}.canary_url,
              "a policy written before s9 has no endpoint keys and keeps the "
              "shipped ones -- an absent key is a file from another version");
        check(sysp.naked_resolvers.empty(),
              "and no resolver baseline, which is what refuses system-verified");
        check(sysp.dns == DnsMode::System,
              "a hand-edited 'system' loads as system rather than being tidied away");
        check(egress_check(sysp, mkobs(), kNow) == Verdict::DnsSystem,
              "so the refusal names the actual problem: the host resolver");
        std::remove(sysf.c_str());

        // Anything nobody has heard of has no honest sentence to say about it.
        const std::string junkf = tmp_path("delr_selftest_egress_junk.json");
        { std::ofstream o(junkf);
          o << R"({"version":1,"egress":{"interface":"wg0","dns":"telepathy"}})"; }
        // Absent and present-but-empty are different facts. A person who
        // cleared the lookup-check box meant it, and a loader that helpfully
        // restored the default would switch a check back on behind them --
        // silently, since the only visible effect is that checks stop refusing.
        const std::string emptyf = tmp_path("delr_selftest_egress_empty.json");
        { std::ofstream o(emptyf);
          o << R"({"version":1,"egress":{"interface":"wg0","dns":"proxied",)"
               R"("proxy":"socks5h://127.0.0.1:1080",)"
               R"("naked_exit":"198.51.100.7","canary_url":""}})"; }
        const EgressPolicy emptyp = egress_policy_load(emptyf);
        check(emptyp.canary_url.empty(),
              "an endpoint cleared on purpose stays cleared across a load");
        check(emptyp.echo_url == EgressPolicy{}.echo_url,
              "while the key that was never written still defaults");
        check(egress_check(emptyp, mkobs(), kNow) == Verdict::CanaryDisabled,
              "and the emptied one refuses by name, which is the point of "
              "keeping the two apart");
        std::remove(emptyf.c_str());

        check(egress_policy_load(junkf).dns == DnsMode::Unset,
              "but an unrecognised mode falls to unset, which refuses");
        std::remove(junkf.c_str());

        // First run, and a broken file. Both must land on the policy that
        // refuses everything rather than on a half-filled one.
        std::string merr;
        const EgressPolicy missing =
            egress_policy_load(tmp_path("delr_no_such_egress.json"), &merr);
        check(merr.empty() && missing.interface_name.empty() &&
                  missing.dns == DnsMode::Unset,
              "a missing policy file is first-run, not an error -- and first-run "
              "is the policy that allows nothing");
        check(egress_check(missing, mkobs(), kNow) != Verdict::Pass,
              "which refuses");

        const std::string badf = tmp_path("delr_selftest_egress_bad.json");
        { std::ofstream o(badf); o << "{ this is not json"; }
        std::string berr;
        const EgressPolicy bad = egress_policy_load(badf, &berr);
        check(!berr.empty() && bad.interface_name.empty(),
              "and malformed JSON reports rather than half-loading");
        std::remove(badf.c_str());

        std::remove(f.c_str());
    }

    std::printf("\nthe v6 routing table\n");
    {
        // /proc/net/ipv6_route, as the kernel writes it: ten fields, hex,
        // dest / dest_len / src / src_len / next_hop / metric / refcnt / use /
        // flags / dev.
        const std::string zeros(32, '0');
        auto line = [&](const std::string& dest, const char* dlen, const char* flags,
                        const char* dev) {
            return dest + " " + dlen + " " + zeros + " 00 " + zeros +
                   " 00000400 00000000 00000000 " + flags + " " + dev + "\n";
        };
        const std::string via_wg0  = line(zeros, "00", "00000001", "wg0");
        const std::string via_eth0 = line(zeros, "00", "00000003", "eth0");
        // A /64 on the local segment is not a way out.
        const std::string lan = line("20010db8000000000000000000000000", "40", "00000001", "eth0");

        check(v6_default_route("", "wg0") == V6Route::None, "an empty table routes nothing");
        check(v6_default_route(lan, "wg0") == V6Route::None, "a /64 is not a default route");
        check(v6_default_route(via_wg0, "wg0") == V6Route::TunnelOnly,
              "a default route out the tunnel is the one we want");
        check(v6_default_route(via_eth0, "wg0") == V6Route::OffTunnel,
              "a default route out anything else is the leak");
        check(v6_default_route(via_wg0 + via_eth0, "wg0") == V6Route::OffTunnel,
              "and one leak outranks any number of good routes");
        check(v6_default_route(lan + via_wg0, "wg0") == V6Route::TunnelOnly,
              "other routes do not distract from the default");

        // ── a tunnel that is more than one device ────────────────────────────
        // Surfshark's WireGuard carries v4 on `surfshark_wg` and v6 on
        // `surfshark_ipv6`. The v6 default goes out a device that is not the
        // bind device, and reading that as a leak refuses a machine whose
        // traffic is entirely inside the tunnel. Found by pointing the app at
        // a real VPN for the first time; every hermetic check before this one
        // agreed with the assumption, because they were written by whoever
        // made it.
        const std::string via_v6dev = line(zeros, "00", "00000001", "surfshark_ipv6");
        check(v6_default_route(via_v6dev, "surfshark_wg") == V6Route::OffTunnel,
              "a sibling device is a leak when nobody said it was the tunnel");
        check(v6_default_route(via_v6dev, "surfshark_wg", {"surfshark_ipv6"}) ==
                  V6Route::TunnelOnly,
              "and is not, once it is named -- the refusal a real VPN hit");
        check(v6_default_route(via_v6dev + via_eth0, "surfshark_wg", {"surfshark_ipv6"}) ==
                  V6Route::OffTunnel,
              "naming a sibling widens the tunnel and does not blind the check");
        check(v6_default_route(via_eth0, "surfshark_wg", {"surfshark_ipv6"}) ==
                  V6Route::OffTunnel,
              "a device nobody named is still a leak with a list present");
        check(v6_default_route(via_wg0, "wg0", {}) == V6Route::TunnelOnly,
              "an empty list is exactly the behaviour that shipped before it");
        check(v6_default_route(via_v6dev, "", {"surfshark_ipv6"}) == V6Route::TunnelOnly,
              "the list stands alone -- it is not a modifier on the bind device");
        check(v6_default_route(via_v6dev, "surfshark_wg", {" surfshark_ipv6 "}) ==
                  V6Route::TunnelOnly,
              "and a name typed with spaces around it is the same name");
        check(v6_default_route(via_eth0, "surfshark_wg", {""}) == V6Route::OffTunnel,
              "an empty entry matches nothing rather than everything");
        check(v6_default_route(via_v6dev, "surfshark_wg", {"surfshark_ipv"}) ==
                  V6Route::OffTunnel,
              "matching is exact: a prefix of the name is not the name");

        // An unreachable default is the OPPOSITE of a leak, and it is what a
        // v6-less host looks like when the file exists anyway.
        check(v6_default_route(line(zeros, "00", "00000201", "lo"), "wg0") == V6Route::None,
              "a reject route on lo is refusal, not egress");
        check(v6_default_route(line(zeros, "00", "00000203", "eth0"), "wg0") == V6Route::None,
              "a reject route anywhere is refusal, not egress");
        check(v6_default_route(line(zeros, "00", "00000002", "eth0"), "wg0") == V6Route::None,
              "a route that is not up cannot carry anything");

        check(v6_default_route("not a routing table at all\n", "wg0") == V6Route::Unreadable,
              "content we cannot make ten fields of is unreadable, not clean");
        check(v6_default_route("garbage\n" + via_wg0, "wg0") == V6Route::TunnelOnly,
              "but one bad line among readable ones does not blind us");
        check(v6_default_route(via_eth0, "eth0") == V6Route::TunnelOnly,
              "the tunnel is whichever interface the policy named");
    }

    std::printf("\nwhich device would a packet leave by (the setup path's hint)\n");
    {
        const std::vector<DeviceAddress> host = {
            {"lo",   "127.0.0.1"},
            {"eth0", "192.168.1.40"},
            {"eth0", "fe80::a11"},
            {"wg0",  "10.7.0.2"},
        };

        check(device_for_address("10.7.0.2", host).state == Detect::Found,
              "the address the kernel would send from names a device");
        check(device_for_address("10.7.0.2", host).device == "wg0",
              "and it is the right one");
        check(device_for_address("192.168.1.40", host).device == "eth0",
              "the ordinary connection resolves the same way");

        // The whole point of asking the kernel: whichever device it picked is
        // the answer, with no opinion here about which one SHOULD have carried
        // it. A detector that preferred a name would be the guess this replaced.
        check(device_for_address(" 10.7.0.2 ", host).device == "wg0",
              "whitespace is not part of an address");
        check(device_for_address("fe80::a11%wg0", host).device == "eth0",
              "a scope id identifies an interface, not an address, and is not "
              "matched on");

        check(device_for_address("127.0.0.1", host).state == Detect::NoRoute,
              "an address only loopback claims means the packet went nowhere -- "
              "and `lo` must never be offered as a tunnel to paste into a box");
        check(device_for_address("203.0.113.9", host).state == Detect::Unmatched,
              "an address no interface here claims is unmatched, which is a "
              "different problem from having no route");
        check(device_for_address("", host).state == Detect::NotRun,
              "nothing to match on is not an answer");

        // Two devices, one address. Real enough to matter (a bridge, a stale
        // duplicate) and the one case where guessing would write the wrong name
        // into the field that decides where every socket binds.
        const std::vector<DeviceAddress> twice = {
            {"eth0", "192.168.1.40"}, {"eth1", "192.168.1.40"}};
        check(device_for_address("192.168.1.40", twice).state == Detect::Ambiguous,
              "two devices claiming one address is refused, not resolved by "
              "picking the first");
        const std::vector<DeviceAddress> dupe = {
            {"eth0", "192.168.1.40"}, {"eth0", "192.168.1.40"}};
        check(device_for_address("192.168.1.40", dupe).state == Detect::Found,
              "but the same device listed twice is one device, which getifaddrs "
              "does routinely");

        // `lo` never wins, even when something else is available -- it is
        // skipped rather than ranked.
        const std::vector<DeviceAddress> shared = {
            {"lo", "10.7.0.2"}, {"wg0", "10.7.0.2"}};
        check(device_for_address("10.7.0.2", shared).device == "wg0",
              "loopback is never the way out");
    }

    std::printf("\nis the detected device plausibly a tunnel\n");
    {
        const DeviceFound wg{Detect::Found, "wg0"};
        const DeviceFound eth{Detect::Found, "eth0"};
        const DeviceFound none{Detect::NoRoute, ""};

        check(tunnel_check(wg, "eth0") == TunnelCheck::Distinct,
              "a device that is not the one the baseline was recorded on is "
              "consistent with a tunnel");
        check(tunnel_check(eth, "eth0") == TunnelCheck::NotUp,
              "the very device the baseline was recorded on means the VPN is "
              "off -- the guard that stops `eth0` being written in as a tunnel");
        check(tunnel_check(eth, " eth0 ") == TunnelCheck::NotUp,
              "and trimming is not a way around it");
        check(tunnel_check(wg, "") == TunnelCheck::Unchecked,
              "with no baseline device there is nothing to compare against, and "
              "saying so beats implying a check that did not happen");
        check(tunnel_check(none, "eth0") == TunnelCheck::NoDevice,
              "nothing detected is nothing to judge");
        check(tunnel_check({Detect::Found, ""}, "eth0") == TunnelCheck::NoDevice,
              "a Found with no name is not a device, whatever it claims");

        // Distinct is NOT a claim that the tunnel works. The proof is a
        // preflight, two steps later, and nothing here may stand in for it.
        check(tunnel_check(wg, "eth0") != TunnelCheck::NotUp,
              "and `Distinct` only ever rules the one thing out");
    }

    std::printf("\nwhich address is the tunnel's own\n");
    {
        check(iface_pick_address({}) == "", "an interface with no addresses has none to bind");
        check(iface_pick_address({"fe80::a11%wg0"}) == "",
              "link-local is not an address you can leave through");
        check(iface_pick_address({"127.0.0.1"}) == "", "nor is loopback");
        check(iface_pick_address({"fe80::a11%wg0", "10.7.0.2"}) == "10.7.0.2",
              "the tunnel's v4 is the address both sides will name");
        check(iface_pick_address({"fd00::2", "10.7.0.2"}) == "10.7.0.2",
              "v4 wins outright, whatever the order");
        check(iface_pick_address({"fe80::a11%wg0", "fd00::2"}) == "fd00::2",
              "a v6-only tunnel still has one usable address");
        check(iface_pick_address({" 10.7.0.2 "}) == "10.7.0.2", "whitespace is not part of it");
        check(iface_pick_address({"010.7.0.2"}) == "",
              "an ambiguous address is not an address (leading zero)");
    }

    std::printf("\nwhat the preflight echo said\n");
    {
        check(echo_read("203.0.113.9\n") == "203.0.113.9", "a bare answer is the easy case");
        check(echo_read("{\"ip\":\"203.0.113.9\"}") == "203.0.113.9", "so is a scrap of JSON");
        check(echo_read("Your IP address is 203.0.113.9.") == "203.0.113.9",
              "a trailing full stop is punctuation, not an octet");
        check(echo_read("203.0.113.9 203.0.113.9") == "203.0.113.9",
              "the same address twice is still one answer");
        check(echo_read("2001:db8::1\n") == "2001:db8::1", "v6 reads the same way");
        check(echo_read("") == "", "an empty body says nothing");
        check(echo_read("could not determine your address") == "", "and neither does prose");
        // 1.0.0.1 is a valid address AND a version number. An echo that needs
        // disambiguating is pointed at the wrong service.
        check(echo_read("delr 1.0.0.1 -- you are 203.0.113.9") == "",
              "two readable addresses is ambiguity, and ambiguity is no answer");
        check(echo_read(std::string(5000, ' ') + "203.0.113.9") == "",
              "an answer buried past 4k is not an echo service");
        check(addr_kind(echo_read("10.0.0.4\n")) == AddrKind::Private,
              "a private echo is read, not discarded -- ExitPrivate is a real verdict");
    }

    std::printf("\nwhat the DNS canary said\n");
    {
        const std::string naked = "198.51.100.7";
        const std::vector<std::string> none;
        check(canary_read("203.0.113.10", naked, none) == Canary::Clean,
              "a public answer that is not ours went out with the tunnel");
        check(canary_read(naked, naked, none) == Canary::Leaked,
              "our own address asking is the leak this exists to see");
        check(canary_read("192.168.1.1", naked, none) == Canary::Leaked,
              "so is something inside the building answering");
        check(canary_read("127.0.0.1", naked, none) == Canary::Leaked, "and so is a local stub");
        check(canary_read("", naked, none) == Canary::Failed, "no answer is not evidence of safety");
        check(canary_read("nonsense", naked, none) == Canary::Failed, "nor is an unreadable one");
        check(canary_read("203.0.113.10", "", none) == Canary::Clean,
              "with no baseline, public and readable is the whole of what can be known");
        check(canary_read("198.51.100.7 ", naked, none) == Canary::Leaked, "whitespace does not launder it");

        // ── s9: the resolver baseline, which is what makes SystemVerified a
        // mode rather than a rename of System. Every one of these answers is a
        // perfectly ordinary public address; the ONLY thing that tells them
        // apart is having watched them with the tunnel off.
        const std::vector<std::string> isp = {"198.51.100.60", "198.51.100.61"};
        check(canary_read("198.51.100.60", naked, isp) == Canary::Leaked,
              "a resolver that answers with the tunnel down, answering with it "
              "up, is the ordinary leak -- and it is a public address that "
              "looks like nothing in particular");
        check(canary_read("198.51.100.61", naked, isp) == Canary::Leaked,
              "and so is the SECOND one in the pool, which is the entire reason "
              "this is a list: recognising only the sampled resolver would wave "
              "its sibling through while looking verified");
        check(canary_read("203.0.113.10", naked, isp) == Canary::Clean,
              "a resolver never seen without the tunnel is the tunnel's, as far "
              "as this can honestly tell");
        check(canary_read("198.51.100.60", "", isp) == Canary::Leaked,
              "the resolver baseline stands on its own -- no exit baseline needed");
        check(canary_read("198.51.100.60 ", naked, isp) == Canary::Leaked,
              "whitespace does not launder this one either");
        check(canary_read("::ffff:198.51.100.60", naked, isp) == Canary::Leaked,
              "nor does a v4-in-v6 spelling of the same address");

        // Both baselines are used ONLY to fail. A garbage baseline removes a way
        // to catch a leak; it can never manufacture one, and it can never
        // manufacture a pass either.
        const std::vector<std::string> junk = {"", "nonsense", "10.0.0.1", "127.0.0.1"};
        check(canary_read("203.0.113.10", naked, junk) == Canary::Clean,
              "unreadable and private entries in the baseline match nothing");
        check(canary_read("10.0.0.1", naked, junk) == Canary::Leaked,
              "and a private answer is still the leak, by the rule that was "
              "always there rather than by matching the junk");
    }

    std::printf("\nreadings become an observation\n");
    {
        const EgressPolicy p = mkpolicy();
        const std::string zeros(32, '0');
        const std::string via_wg0 = zeros + " 00 " + zeros + " 00 " + zeros +
                                    " 00000400 00000000 00000000 00000001 wg0\n";
        const std::string via_eth0 = zeros + " 00 " + zeros + " 00 " + zeros +
                                     " 00000400 00000000 00000000 00000003 eth0\n";

        // What the shim reports when everything is exactly right.
        ProbeReadings r;
        r.interface_present   = true;
        r.interface_up        = true;
        r.interface_addresses = {"fe80::a11%wg0", "10.7.0.2"};
        r.bound         = true;
        r.bound_address = "10.7.0.2";
        r.routes        = ProbeReadings::RouteSource::Text;
        r.routes_text   = via_wg0;
        r.echo_ran      = true;
        r.echo_body     = "203.0.113.9\n";
        r.canary_ran    = true;
        r.canary_answered_by = "203.0.113.10";
        r.observed_at_s = 1000;

        const EgressObservation o = observation_from(r, p);
        check(o.interface_address == "10.7.0.2", "the observation names the tunnel's own address");
        check(o.bound_address == "10.7.0.2", "and the address the socket actually got");
        check(!o.v6_default_offtunnel, "a tunnel-only route table is not a leak");
        check(o.observed_exit == "203.0.113.9", "the echo becomes the observed exit");
        check(o.canary == Canary::Clean, "the whoami becomes the canary");
        check(egress_check(p, o, 1100) == Verdict::Pass,
              "and honest readings from a healthy tunnel pass the policy");

        // A default-constructed observer has looked at nothing, and must not
        // pass on silence.
        const EgressObservation blind = observation_from(ProbeReadings{}, p);
        check(!blind.interface_present && !blind.bound, "unread fields stay unread");
        check(blind.v6_default_offtunnel, "and an unread routing table fails closed");
        check(blind.canary == Canary::NotRun, "a canary nobody ran did not pass");
        check(!egress_may_fetch(p, blind, 1100), "a blind observer never allows a fetch");

        // One thing wrong at a time, each landing on its own verdict.
        ProbeReadings v6 = r; v6.routes_text = via_wg0 + via_eth0;
        check(egress_check(p, observation_from(v6, p), 1100) == Verdict::V6OffTunnel,
              "a v6 default around the tunnel refuses, tunnel up and all");

        ProbeReadings unread = r; unread.routes = ProbeReadings::RouteSource::Unread;
        check(egress_check(p, observation_from(unread, p), 1100) == Verdict::V6OffTunnel,
              "a routing table nobody read refuses the same way");

        ProbeReadings nov6 = r; nov6.routes = ProbeReadings::RouteSource::Absent;
        check(egress_check(p, observation_from(nov6, p), 1100) == Verdict::Pass,
              "but a kernel with no v6 at all has nothing to leak, and is not punished");

        ProbeReadings naked = r; naked.echo_body = p.naked_exit;
        check(egress_check(p, observation_from(naked, p), 1100) == Verdict::ExitNaked,
              "an echo of our own address is the refusal the module exists for");

        ProbeReadings leak = r; leak.canary_answered_by = p.naked_exit;
        check(egress_check(p, observation_from(leak, p), 1100) == Verdict::CanaryLeaked,
              "a lookup that went out naked refuses, HTTP notwithstanding");

        ProbeReadings noecho = r; noecho.echo_ran = false;
        check(egress_check(p, observation_from(noecho, p), 1100) == Verdict::ExitUnobserved,
              "a preflight that did not echo produced no exit to judge");

        ProbeReadings nocanary = r; nocanary.canary_ran = false;
        check(egress_check(p, observation_from(nocanary, p), 1100) == Verdict::CanaryNotRun,
              "and one that did not look up names cannot say the lookup was clean");

        // ── s9: the whole SystemVerified path, readings to verdict ───────────
        // The point of these four is that the readings are IDENTICAL to the
        // healthy ones above except for the resolver that answered, and that
        // resolver is an ordinary public address. Before the baseline existed,
        // every one of these read as Clean.
        {
            EgressPolicy sv = mkpolicy();
            sv.dns = DnsMode::SystemVerified;
            sv.proxy.clear();
            sv.naked_resolvers = {"198.51.100.60", "198.51.100.61"};

            check(egress_check(sv, observation_from(r, sv), 1100) == Verdict::Pass,
                  "system-verified passes on a tunnel whose lookups are answered "
                  "by a resolver never seen without it");

            ProbeReadings isp = r; isp.canary_answered_by = "198.51.100.60";
            check(egress_check(sv, observation_from(isp, sv), 1100) == Verdict::CanaryLeaked,
                  "and refuses when the resolver that answers without the tunnel "
                  "answers with it up -- the ordinary leak, invisible until s9");

            ProbeReadings sibling = r; sibling.canary_answered_by = "198.51.100.61";
            check(egress_check(sv, observation_from(sibling, sv), 1100) == Verdict::CanaryLeaked,
                  "including via the sibling in the pool, which a single recorded "
                  "resolver would have waved through while reporting verified");

            EgressPolicy one = sv; one.naked_resolvers = {"198.51.100.60"};
            check(egress_check(one, observation_from(sibling, one), 1100) == Verdict::Pass,
                  "and that is not a hypothetical: with only the first recorded, "
                  "the very same leak passes");
        }

        ProbeReadings unbound = r; unbound.bound = false; unbound.bound_address = "";
        check(egress_check(p, observation_from(unbound, p), 1100) == Verdict::NotBound,
              "a socket that did not bind is the killswitch working");

        ProbeReadings other = r; other.interface_addresses = {"10.7.0.9"};
        check(egress_check(p, observation_from(other, p), 1100) == Verdict::BindMismatch,
              "and a bind to something that is not the tunnel's address is caught");

        // Pinned resolvers: the address we SENT to is the one the policy
        // compares, not the address the whoami reported back.
        EgressPolicy pin = p;
        pin.dns = DnsMode::Pinned;
        pin.resolver = "10.7.0.1";
        ProbeReadings pr = r;
        check(egress_check(pin, observation_from(pr, pin), 1100) == Verdict::ResolverMismatch,
              "an unreported resolver cannot satisfy a pinned policy");
        pr.resolver_used = "10.7.0.1";
        check(egress_check(pin, observation_from(pr, pin), 1100) == Verdict::Pass,
              "the resolver we asked is the one the policy checks");
        pr.resolver_used = "9.9.9.9";
        check(egress_check(pin, observation_from(pr, pin), 1100) == Verdict::ResolverMismatch,
              "and asking a different one is a mismatch even when the canary is clean");
    }

    // ── PageRules: what makes a fetched page a NotFound ──────────────────────

    std::printf("\npage text normalising\n");
    check(page_text("<p>No <b>results</b> found.</p>") == "no results found.",
          "tags come out and the words survive");
    check(page_text("a<br>b") == "a b",
          "a tag is a word boundary, not a deletion");
    check(page_text("No&nbsp;results") == "no results",
          "&nbsp; is a space like any other");
    check(page_text("Smith &amp; Sons") == "smith & sons",
          "an entity we know decodes; one we do not stays literal");
    check(page_text("R&D dept") == "r&d dept",
          "a bare ampersand is not an entity and is not eaten");
    check(page_text("<script>var s='no results found';</script>Listed") == "listed",
          "a marker inside a script matches the site's code, not its page");
    check(page_text("<style>.x{content:'no results'}</style>Listed") == "listed",
          "and the same for a stylesheet");
    check(page_text("<!-- no results found --><p>Listed</p>") == "listed",
          "a comment is skipped to its terminator, markup inside it and all");
    check(page_text("  A\n\t B  ") == "a b",
          "whitespace collapses and the ends are trimmed");
    check(page_text("").empty() && page_text("<div></div>").empty(),
          "a page with no text has no text");

    std::printf("\npage marker matching\n");
    {
        const std::string t = page_text("<h1>No Results Found</h1>");
        check(page_contains(t, "no results found"), "a marker matches its page");
        check(page_contains(t, "No&nbsp;Results"),
              "the marker is normalised too, so an author can write it either way");
        check(!page_contains(t, ""),
              "an empty marker matches nothing -- that is how a rules file "
              "silently starts reporting every page as a hit");
    }

    std::printf("\npage rule validation\n");
    {
        PageRule ok;
        ok.broker_id   = "acme";
        ok.fingerprint = {"acme people search"};
        ok.present     = {"view full report"};
        ok.absent      = {"no results found"};
        ok.reviewed    = "2026-08-01";

        check(rules_validate({ok}).empty(), "a complete rule validates clean");

        PageRule nofp = ok; nofp.fingerprint.clear();
        check(rules_validate({nofp}).size() == 1,
              "a rule with no fingerprint cannot tell the broker's page from a "
              "login wall, and is refused");

        PageRule noabs = ok; noabs.absent.clear();
        check(rules_validate({noabs}).size() == 1,
              "and one with no absent marker can never report a removal");

        PageRule tiny = ok; tiny.absent = {"no"};
        check(rules_validate({tiny}).size() == 1, "a two-letter marker is caught");

        PageRule both = ok; both.absent.push_back("View Full Report");
        check(rules_validate({both}).size() == 1,
              "a string in both lists guarantees Ambiguous forever while "
              "looking configured");

        PageRule dated = ok; dated.reviewed = "2026-13-40";
        check(rules_validate({dated}).size() == 1, "a malformed review date is caught");

        PageRule anon = ok; anon.broker_id.clear();
        check(!rules_validate({anon}).empty(), "a rule with no broker is caught");
        check(rules_validate({ok, ok}).size() == 1, "and so is a duplicate");

        Roster r = {mk("acme", Method::Web)};
        check(rules_validate({ok}, &r).empty(), "a rule for a known broker is fine");
        Roster other = {mk("notacme", Method::Web)};
        check(rules_validate({ok}, &other).size() == 1,
              "a rule for a broker the roster has never heard of is a dead entry");

        check(rules_find({ok}, "acme") != nullptr && rules_find({ok}, "nope") == nullptr,
              "lookup answers, and answers null when it has nothing");
    }

    std::printf("\nrule freshness\n");
    {
        PageRule r;
        r.reviewed = "2026-08-01";
        check(rule_age_days(r, "2026-08-17") == 16, "age is counted in days");
        check(!rule_stale(r, "2026-08-17"), "a rule read this month is not stale");
        check(rule_stale(r, "2027-09-01"), "one read two summers ago is");
        check(rule_age_days(r, "2026-07-01") == -1, "a review in the future is unusable");
        PageRule never;
        check(rule_age_days(never, "2026-08-17") == -1 && rule_stale(never, "2026-08-17"),
              "a rule nobody has ever read counts as stale, not as fresh");
    }

    std::printf("\npage verdicts: the status comes first\n");
    {
        PageRule r;
        r.broker_id = "acme";
        r.fingerprint = {"acme people search"};
        r.present = {"view full report"};
        r.absent  = {"no results found"};

        // The body says "no results found" every time below. A refused request
        // is not a page about the listing, and reading it as one is how a bot
        // wall becomes a removal.
        const std::string body =
            "<html><body><h1>Acme People Search</h1><p>No results found.</p></body></html>";

        check(page_check(&r, 403, body) == PageVerdict::HttpBlocked,
              "a 403's body belongs to the bot wall, not to the broker's page");
        check(page_check(&r, 429, body) == PageVerdict::HttpThrottled,
              "a 429 is the site asking us to slow down");
        check(page_check(&r, 503, body) == PageVerdict::HttpServerError,
              "a 5xx is their failure, not an answer");
        check(page_check(&r, 404, body) == PageVerdict::HttpDead,
              "a 404 is never a removal -- brokers retire slugs and re-serve "
              "the same record under a new one");
        check(page_check(&r, 410, body) == PageVerdict::HttpDead, "and 410 with it");
        check(page_check(&r, 302, body) == PageVerdict::HttpUnexpected,
              "an unfollowed redirect is not a page");
        check(page_check(&r, 0, body) == PageVerdict::NoResponse,
              "and no response at all is not a page either");
        check(page_check(&r, 200, body) == PageVerdict::Absent,
              "the same body at 200 is the answer we came for");
    }

    std::printf("\npage verdicts: is this even the right page\n");
    {
        PageRule r;
        r.broker_id = "acme";
        r.fingerprint = {"acme people search"};
        r.present = {"view full report"};
        r.absent  = {"no results found"};

        check(page_check(nullptr, 200, "anything") == PageVerdict::NoRule,
              "no rule means the listing was reached but not read");
        check(page_check(&r, 200, "") == PageVerdict::Empty,
              "a 200 with no text is not a page");
        check(page_check(&r, 200, "<html><body>Sign in to continue</body></html>")
                  == PageVerdict::Unfingerprinted,
              "a login wall does not carry the broker's chrome, and without the "
              "fingerprint it would have read as a clean absence");
        check(page_check(&r, 200,
                  "<h1>Acme People Search</h1><p>Welcome to our new site!</p>")
                  == PageVerdict::Silent,
              "the broker's page saying neither thing is a rotted rule, not a verdict");
        check(page_check(&r, 200,
                  "<h1>Acme People Search</h1><p>No results found.</p>"
                  "<a>View full report</a>") == PageVerdict::Ambiguous,
              "a page that reads as both is a broken rule -- picking a winner "
              "would be picking which lie to tell");
    }

    std::printf("\npage verdicts: the listing's own details\n");
    {
        PageRule r;
        r.broker_id = "acme";
        r.fingerprint = {"acme people search"};
        r.present = {"view full report"};
        r.absent  = {"no results found"};
        r.needs_needle = true;

        PageNeedles n;
        n.terms = {"jane q public", "centerville"};

        const std::string mine =
            "<h1>Acme People Search</h1><h2>Jane Q Public</h2>"
            "<p>Centerville, TN</p><a>View full report</a>";
        const std::string someone_else =
            "<h1>Acme People Search</h1><h2>John Smith</h2><a>View full report</a>";

        check(page_check(&r, 200, mine, n) == PageVerdict::Present,
              "the presence marker plus the person is a sighting");
        check(page_check(&r, 200, someone_else, n) == PageVerdict::NeedleAbsent,
              "the presence marker WITHOUT the person is the template, not the "
              "listing -- and on a per-person page that is an absence");
        check(page_check(&r, 200,
                  "<h1>Acme People Search</h1><p>Nothing here.</p>", n)
                  == PageVerdict::NeedleAbsent,
              "so is the broker's page with no markers and none of the details");
        check(page_check(&r, 200, mine) == PageVerdict::NoNeedles,
              "a rule that checks identity and gets no identity refuses rather "
              "than falling back to the marker");
        check(page_check(&r, 200,
                  "<h1>Acme People Search</h1><p>No results found.</p>", n)
                  == PageVerdict::Absent,
              "and the broker's own words about absence still outrank ours");

        PageNeedles all = n;
        all.require_all = true;
        check(page_check(&r, 200,
                  "<h1>Acme People Search</h1><h2>Jane Q Public</h2>"
                  "<a>View full report</a>", all) == PageVerdict::NeedleAbsent,
              "under require_all, a listing missing one term is not confirmed");

        PageRule loose = r;
        loose.needs_needle = false;
        check(page_check(&loose, 200, someone_else, n) == PageVerdict::Present,
              "a rule that did not opt into identity matching cannot use it, "
              "and reports the marker it was given");
        check(page_check(&loose, 200,
                  "<h1>Acme People Search</h1><p>Nothing here.</p>", n)
                  == PageVerdict::Silent,
              "nor may it infer an absence from details it was never told to check");
    }

    std::printf("\npage verdicts are nameable and say nothing\n");
    {
        const PageVerdict all[] = {
            PageVerdict::Present, PageVerdict::Absent, PageVerdict::NeedleAbsent,
            PageVerdict::NoRule, PageVerdict::NoNeedles, PageVerdict::Unfingerprinted,
            PageVerdict::Ambiguous, PageVerdict::Silent, PageVerdict::Empty,
            PageVerdict::NoResponse, PageVerdict::HttpDead, PageVerdict::HttpBlocked,
            PageVerdict::HttpThrottled, PageVerdict::HttpServerError,
            PageVerdict::HttpUnexpected, PageVerdict::HttpBlockedEgress,
            PageVerdict::HttpBlockedClient, PageVerdict::FunnelOnly};
        bool named = true, spoke = true, quiet = true;
        for (PageVerdict v : all) {
            const std::string nm = page_verdict_name(v);
            const std::string tx = page_verdict_text(v);
            if (nm.empty()) named = false;
            if (tx.size() < 12) spoke = false;
            // No URL, no host, no page content ever reaches a verdict string.
            if (tx.find("http") != std::string::npos ||
                tx.find("://") != std::string::npos ||
                tx.find(".com") != std::string::npos) quiet = false;
        }
        check(named, "every page verdict has a name");
        check(spoke, "and an actionable sentence to go with it");
        check(quiet, "and none of them carries a URL");
        check(page_verdict_is_clean(PageVerdict::Present) &&
              page_verdict_is_clean(PageVerdict::Absent) &&
              page_verdict_is_clean(PageVerdict::NeedleAbsent) &&
              !page_verdict_is_clean(PageVerdict::Silent) &&
              !page_verdict_is_clean(PageVerdict::HttpDead),
              "three verdicts answer the question; the rest are refusals");
    }

    std::printf("\nthe three walls, told apart (s15)\n");
    {
        // The vocabulary exists because one `Blocked` made three problems with
        // three different owners look like one. Each of these pins a wall the
        // first live checks actually hit.
        const std::string vpn_wall =
            "<html><body><h1>Access Denied</h1><p>We do not allow connections "
            "from VPN or proxy services.</p></body></html>";
        const std::string bot_wall =
            "<html><body><h1>Access Denied</h1><p>Please enable JavaScript to "
            "continue.</p></body></html>";
        const std::string mute_wall =
            "<html><body><h1>403 Forbidden</h1></body></html>";

        check(refusal_attribute(vpn_wall) == PageVerdict::HttpBlockedEgress,
              "a wall that names VPNs refused the address, and says so");
        check(refusal_attribute(bot_wall) == PageVerdict::HttpBlockedClient,
              "a wall that asks for JavaScript refused the client, not the exit");
        check(refusal_attribute(mute_wall) == PageVerdict::HttpBlocked,
              "a wall that says only 'forbidden' is left unattributed -- "
              "guessing here sends the user to fix the wrong thing");
        check(refusal_attribute("") == PageVerdict::HttpBlocked,
              "and a wall with no words at all stays unattributed");

        // The Ambiguous rule, applied to walls: two stories is no story.
        const std::string both =
            "<html><body><p>VPN traffic is not permitted and you must enable "
            "JavaScript.</p></body></html>";
        check(refusal_attribute(both) == PageVerdict::HttpBlocked,
              "a wall telling both stories is telling neither");

        // Generic refusal words are deliberately absent from both sets: they
        // are what plain Blocked already means.
        check(refusal_attribute("<p>Access denied. Request blocked.</p>")
                  == PageVerdict::HttpBlocked,
              "generic anger is not attribution");

        PageRule r;
        r.broker_id = "acme";
        r.fingerprint = {"acme people search"};
        r.present = {"view full report"};
        r.absent = {"no results found"};

        check(page_check(&r, 403, vpn_wall) == PageVerdict::HttpBlockedEgress &&
              page_check(&r, 403, bot_wall) == PageVerdict::HttpBlockedClient &&
              page_check(&r, 401, vpn_wall) == PageVerdict::HttpBlockedEgress,
              "page_check routes 401 and 403 through the wall's own words");

        // The listing markers must STILL never run over a wall's body, however
        // the wall is attributed. This is the s8 invariant and it survives.
        const std::string wall_saying_absent =
            "<html><body><h1>Acme People Search</h1><p>No results found.</p>"
            "<p>Please enable JavaScript.</p></body></html>";
        check(page_check(&r, 403, wall_saying_absent) == PageVerdict::HttpBlockedClient,
              "a wall echoing the broker's own absence copy is still a wall");

        // Whose fault, and therefore whose streak.
        Case k = mkcase("wall-1", "acme");
        k.consecutive_failures = 3;
        check(apply_page_verdict(k, PageVerdict::HttpBlockedEgress, "2026-03-01", 45)
                  .consecutive_failures == 3 &&
              apply_page_verdict(k, PageVerdict::HttpBlockedClient, "2026-03-01", 45)
                  .consecutive_failures == 3,
              "an attributed wall is our configuration, so it does not move the "
              "streak toward calling a live listing dead");
        check(apply_page_verdict(k, PageVerdict::HttpBlocked, "2026-03-01", 45)
                  .consecutive_failures == 4,
              "an UNattributed wall might really be the broker, and still counts");

        check(page_outcome(PageVerdict::HttpBlockedEgress).reason == Reason::EgressBlocked &&
              page_outcome(PageVerdict::HttpBlockedClient).reason == Reason::ClientBlocked &&
              page_outcome(PageVerdict::HttpBlocked).reason == Reason::Blocked,
              "each wall reaches the case under its own name");
        check(page_outcome(PageVerdict::HttpBlockedEgress).outcome == Outcome::Indeterminate &&
              page_outcome(PageVerdict::HttpBlockedClient).outcome == Outcome::Indeterminate &&
              page_outcome(PageVerdict::FunnelOnly).outcome == Outcome::Indeterminate,
              "and none of them rounds to NotFound -- a wall is not a removal");
    }

    std::printf("\na broker with no page to check\n");
    {
        PageRule funnel;
        funnel.broker_id = "funnelco";
        funnel.funnel_only = true;
        funnel.notes = "Lead-capture funnel; results live behind a form.";

        check(!rule_verifiable(&funnel),
              "a funnel-only broker refuses the fetch before it happens");
        check(rule_verifiable(nullptr),
              "but a MISSING rule is still fetchable -- unreadable and "
              "unpublishable are different refusals with different owners");

        // Whatever came back, it is not evidence. Even a perfectly good page.
        check(page_check(&funnel, 200,
                  "<html><body><p>View full report</p></body></html>")
                  == PageVerdict::FunnelOnly,
              "and a 200 from a funnel is still not a listing");
        check(page_check(&funnel, 403, "<p>Access denied</p>") == PageVerdict::FunnelOnly,
              "nor does the status code get a say");

        check(page_outcome(PageVerdict::FunnelOnly).reason == Reason::NoListingPage,
              "it reaches the case as NoListingPage");

        Case k = mkcase("funnel-1", "funnelco");
        k.consecutive_failures = 2;
        check(apply_page_verdict(k, PageVerdict::FunnelOnly, "2026-03-01", 45)
                  .consecutive_failures == 2,
              "nobody failed, so nothing is counted against anybody");

        // Validation: a funnel rule carries one fact and no markers.
        PageRules ok = {funnel};
        check(rules_validate(ok).empty(),
              "a funnel-only rule needs no fingerprint and no markers");

        PageRule contradictory = funnel;
        contradictory.needs_needle = true;
        PageRules bad = {contradictory};
        check(!rules_validate(bad).empty(),
              "and may not also demand needles from a page that does not exist");

        PageRule littered = funnel;
        littered.present = {"view full report"};
        PageRules junk = {littered};
        check(!rules_validate(junk).empty(),
              "markers that will never run are a mistake, said out loud");

        // Round-trip: the flag survives the pump.
        const std::string f = tmp_path("delr_funnel_rules.json");
        std::filesystem::remove(f);
        check(rules_save(f, ok), "a funnel-only rule saves");
        PageRules back = rules_load(f);
        check(back.size() == 1 && back[0].funnel_only,
              "and comes back still knowing there is no page");
        std::filesystem::remove(f);
    }

    std::printf("\nthe queues a person can actually act on\n");
    {
        // Three lists, three owners. Collapsing any two is how the app spent
        // six sessions blaming the page rules for a missing profile.
        Caseload c;
        auto add = [&](const char* id, Reason r) {
            Case k = mkcase(id, "acme");
            k.outcome = Outcome::Indeterminate;
            k.reason = r;
            c.push_back(k);
        };
        add("m1", Reason::NoRule);
        add("m2", Reason::PageUnreadable);
        add("w1", Reason::EgressBlocked);
        add("w2", Reason::ClientBlocked);
        add("w3", Reason::Blocked);
        add("d1", Reason::NoListingPage);
        Case live = mkcase("live", "acme");
        live.outcome = Outcome::Listed;
        c.push_back(live);

        check(caseload_unverifiable(c).size() == 2,
              "the maintenance queue holds only what a maintainer can fix");
        check(caseload_walled(c).size() == 3,
              "the walled list holds every refusal from the far end");
        check(caseload_unverifiable_by_design(c).size() == 1,
              "and a broker with no page to check sits in neither");

        // The one that matters: a wall must never look like a rotted rule.
        for (const Case* k : caseload_unverifiable(c))
            check(k->reason != Reason::EgressBlocked &&
                  k->reason != Reason::ClientBlocked &&
                  k->reason != Reason::NoListingPage,
                  std::string("no wall is filed as a maintenance job (") +
                      k->id + ")");
    }

    std::printf("\nwhat a page verdict means to a case\n");
    {
        check(page_outcome(PageVerdict::Present).outcome == Outcome::Listed,
              "a sighting is Listed");
        check(page_outcome(PageVerdict::Absent).outcome == Outcome::NotFound &&
              page_outcome(PageVerdict::NeedleAbsent).outcome == Outcome::NotFound,
              "both absences are NotFound");
        check(page_outcome(PageVerdict::Present).reason == Reason::None &&
              page_outcome(PageVerdict::Absent).reason == Reason::None,
              "a clean fetch carries no reason");

        bool all_indet = true;
        const PageVerdict refusals[] = {
            PageVerdict::NoRule, PageVerdict::NoNeedles, PageVerdict::Unfingerprinted,
            PageVerdict::Ambiguous, PageVerdict::Silent, PageVerdict::Empty,
            PageVerdict::NoResponse, PageVerdict::HttpDead, PageVerdict::HttpBlocked,
            PageVerdict::HttpThrottled, PageVerdict::HttpServerError,
            PageVerdict::HttpUnexpected};
        for (PageVerdict v : refusals)
            if (page_outcome(v).outcome != Outcome::Indeterminate) all_indet = false;
        check(all_indet, "and every refusal is Indeterminate, which never rounds");

        check(page_outcome(PageVerdict::NoRule).reason == Reason::NoRule &&
              page_outcome(PageVerdict::Silent).reason == Reason::PageUnreadable &&
              page_outcome(PageVerdict::HttpBlocked).reason == Reason::Blocked &&
              page_outcome(PageVerdict::HttpDead).reason == Reason::UrlDead,
              "and the reason says whose bug it is");
    }

    std::printf("\napplying a page verdict\n");
    {
        Case k = mkcase("c-page", "acme");
        k.consecutive_failures = 2;

        Case blocked = apply_page_verdict(k, PageVerdict::HttpBlocked, "2026-08-17", 45);
        check(blocked.consecutive_failures == 3,
              "a broker refusing us is a fact about the broker, and counts");
        check(blocked.last_attempt == "2026-08-17" && blocked.last_verified.empty(),
              "a refused check moves the attempt and not the verification");

        Case rotted = apply_page_verdict(k, PageVerdict::Silent, "2026-08-17", 45);
        check(rotted.consecutive_failures == 2,
              "a rotted rule is a fact about US, and must not accumulate into a "
              "case for abandoning the listing");
        check(rotted.reason == Reason::PageUnreadable, "and it is named as ours");
        check(rotted.next_check == "2026-10-01",
              "rescheduled at the normal cadence -- a tunnel may be up tomorrow, "
              "a rule maintainer will not be");

        Case norule = apply_page_verdict(k, PageVerdict::NoRule, "2026-08-17", 45);
        check(norule.consecutive_failures == 2 && norule.reason == Reason::NoRule,
              "a missing rule is the same shape of problem");

        Case seen = apply_page_verdict(k, PageVerdict::Present, "2026-08-17", 45);
        check(seen.outcome == Outcome::Listed && seen.consecutive_failures == 0 &&
              seen.clean_absences == 0 && seen.last_verified == "2026-08-17",
              "a sighting is a clean fetch: streak cleared, absences wiped");

        Case gone = apply_page_verdict(k, PageVerdict::NeedleAbsent, "2026-08-17", 45);
        check(gone.outcome == Outcome::NotFound && gone.clean_absences == 1,
              "an absence is a clean fetch too, and starts the streak");
        check(gone.status == Status::Found,
              "and does NOT promote -- believing it gone is a separate judgment");

        Case twice = apply_page_verdict(gone, PageVerdict::Absent, "2026-10-01", 45);
        check(twice.clean_absences == 2 &&
              promotion_for(twice) == Promotion::Removed,
              "two clean absences is the pattern the promotion rule waits for");
    }

    std::printf("\nthe maintenance queue\n");
    {
        Caseload c;
        Case a = mkcase("c-a", "acme");
        a = apply_page_verdict(a, PageVerdict::NoRule, "2026-08-17", 45);
        Case b = mkcase("c-b", "acme");
        b = apply_page_verdict(b, PageVerdict::Ambiguous, "2026-08-17", 45);
        Case d = mkcase("c-d", "acme");
        d = apply_page_verdict(d, PageVerdict::HttpBlocked, "2026-08-17", 45);
        Case e = mkcase("c-e", "acme");
        e = apply_page_verdict(e, PageVerdict::Absent, "2026-08-17", 45);
        c = {a, b, d, e};

        const std::vector<const Case*> stuck = caseload_unverifiable(c);
        check(stuck.size() == 2,
              "the queue holds the cases WE cannot read, not the ones they refused");
        check(stuck[0]->id == "c-a" && stuck[1]->id == "c-b",
              "and names them, so a report can say how many listings it is not "
              "actually verifying");
    }

    std::printf("\npage rules pump (round-trip fidelity)\n");
    {
        PageRule r;
        r.broker_id    = "acme";
        r.fingerprint  = {"acme people search", "acme inc"};
        r.present      = {"view full report", "background report for"};
        r.absent       = {"no results found"};
        r.needs_needle = true;
        r.reviewed     = "2026-08-01";
        r.notes        = "shape reference";

        const std::string f = tmp_path("delr_selftest_rules.json");
        check(rules_save(f, {r}), "rules save");
        std::string err;
        const PageRules back = rules_load(f, &err);
        check(err.empty() && back.size() == 1, "and load, cleanly");
        if (back.size() == 1) {
            const PageRule& g = back[0];
            check(g.broker_id == r.broker_id && g.fingerprint == r.fingerprint &&
                      g.present == r.present && g.absent == r.absent &&
                      g.needs_needle == r.needs_needle && g.reviewed == r.reviewed &&
                      g.notes == r.notes,
                  "every field survives the round trip -- what you save is what "
                  "you load");
        }
        std::remove(f.c_str());

        std::string err2;
        check(rules_load(tmp_path("delr_no_such_rules.json"), &err2).empty() &&
                  err2.empty(),
              "a missing rules file is a first run, not an error");

        const std::string bad = tmp_path("delr_selftest_rules_bad.json");
        { std::ofstream o(bad); o << "{ this is not json"; }
        std::string err3;
        check(rules_load(bad, &err3).empty() && !err3.empty(),
              "and malformed JSON reports rather than half-loading");
        std::remove(bad.c_str());
    }



    // ── net/Fetch -- the transport ────────────────────────────────────────
    // Everything here is hermetic. Not one check below opens a socket: the
    // url guard is pure, the error vocabulary is a table, the binding is a
    // projection of a policy, and the two calls that DO reach curl are
    // arranged to fail before it -- an empty bind address and a bad url both
    // return before a handle is opened. A selftest that needed the network
    // would be a selftest that fails on a train.
    {
        using namespace delr::net;

        std::printf("\nnet/Fetch -- is this a url we will point a socket at\n");
        check(fetch_url_ok("https://example.com/listing/7"), "https passes");
        check(fetch_url_ok("http://example.com"), "so does plain http");
        check(fetch_url_ok("HTTPS://Example.COM/x"), "the scheme is read case-blind");
        check(!fetch_url_ok(""), "empty is not a url");
        check(!fetch_url_ok("example.com"), "and neither is a bare host");
        check(!fetch_url_ok("file:///etc/passwd"),
              "file:// is refused -- libcurl speaks twenty protocols and a "
              "pasted string must not reach nineteen of them");
        check(!fetch_url_ok("ftp://example.com/x"), "ftp likewise");
        check(!fetch_url_ok("javascript:alert(1)"), "and a scheme that is not a transport");
        check(!fetch_url_ok("https://"), "a scheme with no host is not a url");
        check(!fetch_url_ok("https:///path"), "nor is an empty authority");
        check(!fetch_url_ok("https://user:pw@example.com/x"),
              "credentials in a listing url are refused -- a paste accident or "
              "somebody else's session, and neither goes on a bound handle");
        check(!fetch_url_ok("https://exa mple.com"), "a space is not part of a host");
        check(!fetch_url_ok("https://example.com/\x01"), "nor is a control character");
        check(!fetch_url_ok("https://" + std::string(3000, 'a')), "and there is a length past which we stop");

        std::printf("\nnet/Fetch -- the error vocabulary\n");
        const FetchError all[] = {
            FetchError::None, FetchError::NotBuilt, FetchError::BadUrl,
            FetchError::Refused, FetchError::DnsPinUnavailable,
            FetchError::BindFailed, FetchError::ProxyFailed, FetchError::Resolve,
            FetchError::Connect, FetchError::Tls, FetchError::Timeout,
            FetchError::TooLarge, FetchError::Protocol, FetchError::Other};
        bool named = true, spoken = true, distinct = true;
        for (std::size_t i = 0; i < sizeof all / sizeof all[0]; ++i) {
            const std::string n = fetch_error_name(all[i]);
            const std::string t = fetch_error_text(all[i]);
            if (n.empty()) named = false;
            if (t.size() < 12) spoken = false;
            for (std::size_t j = 0; j < i; ++j)
                if (n == fetch_error_name(all[j])) distinct = false;
        }
        check(named && distinct, "every error has its own log-safe name");
        check(spoken, "and a sentence a window can show");
        check(std::string(fetch_error_name(FetchError::None)) == "ok",
              "none is spelled ok in a log line");

        std::printf("\nnet/Fetch -- whose problem is it\n");
        check(fetch_error_is_ours(FetchError::Refused),
              "a refusal is ours: the policy said no, which says nothing "
              "about the listing");
        check(fetch_error_is_ours(FetchError::BindFailed),
              "a failed bind is ours: the killswitch fired");
        check(fetch_error_is_ours(FetchError::ProxyFailed),
              "a proxy that would not take the connection is ours");
        check(fetch_error_is_ours(FetchError::DnsPinUnavailable),
              "a libcurl that cannot pin is ours");
        check(fetch_error_is_ours(FetchError::NotBuilt),
              "a build with no transport in it is ours");
        check(!fetch_error_is_ours(FetchError::Timeout) &&
              !fetch_error_is_ours(FetchError::Connect) &&
              !fetch_error_is_ours(FetchError::Tls) &&
              !fetch_error_is_ours(FetchError::Resolve),
              "a timeout, a refused connection, a bad certificate and a name "
              "that will not resolve are NOT claimed as ours -- they are "
              "indistinguishable from a broker that is slow or blocking, and "
              "the honest reading of 'cannot tell' does not forgive the site");
        check(!fetch_error_is_ours(FetchError::TooLarge) &&
              !fetch_error_is_ours(FetchError::Protocol) &&
              !fetch_error_is_ours(FetchError::Other),
              "nor is an oversized page, an unreadable reply, or an "
              "unclassified failure");
        check(!fetch_error_is_ours(FetchError::BadUrl),
              "a url that will not parse is not an outage: retrying it "
              "tomorrow would be a lie about what needs fixing");
        check(!fetch_error_is_ours(FetchError::None),
              "and a successful fetch is nobody's problem");

        // The composition the check button makes: an OURS failure takes the
        // egress path, which leaves the failure streak where it was. Asserted
        // here rather than trusted, because the two halves live in different
        // libraries and nothing else pairs them.
        {
            Case k = mkcase("ours-1", "alpha");
            k.consecutive_failures = 2;
            k.last_verified = "2026-02-01";
            const Case after = apply_egress_refusal(k, "2026-03-01");
            check(after.outcome == Outcome::Indeterminate &&
                  after.reason == Reason::NoTunnel,
                  "our own failure records indeterminate/no-tunnel");
            check(after.consecutive_failures == 2,
                  "and does not touch the streak, so an expired subscription "
                  "cannot argue a case toward abandoned");
            check(after.next_check == "2026-03-02",
                  "and comes back tomorrow rather than in 45 days");
        }

        std::printf("\nnet/Fetch -- how the handle is tied to the tunnel\n");
        {
            EgressPolicy p = mkpolicy();          // Proxied, with a socks5h proxy
            EgressObservation o = mkobs();
            FetchBinding b = fetch_binding_from(p, o);
            check(b.bind_address == o.bound_address,
                  "the bind address is the one the observer reported, not the "
                  "interface name and not the policy's idea of it");
            check(b.proxy == p.proxy && b.dns_servers.empty(),
                  "proxied sends the proxy and pins no resolver");

            p.dns = DnsMode::Pinned;
            p.resolver = "10.7.0.1";
            p.proxy.clear();
            b = fetch_binding_from(p, o);
            check(b.dns_servers == "10.7.0.1" && b.proxy.empty(),
                  "and pinned does the opposite");

            p.dns = DnsMode::Unset;
            b = fetch_binding_from(p, o);
            check(b.proxy.empty() && b.dns_servers.empty(),
                  "an undecided policy configures neither -- the refusal comes "
                  "from egress_check, not from a half-built handle");
        }

        std::printf("\nnet/Fetch -- the gate is the function\n");
        {
            FetchRequest req;
            req.url = "https://example.com/listing/7";

            EgressPolicy p = mkpolicy();
            EgressObservation o;                  // default: nothing observed
            FetchResult r = fetch(req, p, o, 1000);
            check(r.error == FetchError::Refused,
                  "an empty observation refuses the fetch rather than trying it");
            check(r.verdict == Verdict::NoInterface,
                  "and carries the verdict, so the caller need not re-run the check");
            check(r.body.empty() && r.status == 0,
                  "a refusal produces no status and no body -- nothing happened");

            EgressPolicy bad;                     // unconfigured
            r = fetch(req, bad, mkobs(), 1000);
            check(r.error == FetchError::Refused && r.verdict == Verdict::Unconfigured,
                  "a policy problem refuses before any observation is consulted");

            p.dns = DnsMode::Proxied;
            p.proxy = "socks5://127.0.0.1:1080";   // the missing 'h'
            r = fetch(req, p, mkobs(), 1000);
            check(r.error == FetchError::Refused && r.verdict == Verdict::ProxyMissing,
                  "a socks5 proxy without the 'h' never reaches a socket -- it "
                  "would resolve the roster here and send it clean");

            req.url = "file:///etc/passwd";
            r = fetch(req, mkpolicy(), mkobs(), 1000);
            check(r.error == FetchError::Refused || r.error == FetchError::BadUrl,
                  "and a url we will not touch is refused either way");
        }

        std::printf("\nnet/Fetch -- there is no unbound path through the file\n");
        {
            FetchRequest req;
            req.url = "https://example.com/";
            FetchBinding nowhere;                  // no address
            const FetchResult r = fetch_unchecked(req, nowhere);
            check(r.error == FetchError::BindFailed || r.error == FetchError::NotBuilt,
                  "even the preflight's own call refuses without an address to "
                  "bind to -- the killswitch holds inside the preflight");

            FetchBinding b;
            b.bind_address = "127.0.0.1";
            req.url = "ftp://example.com/x";
            const FetchResult r2 = fetch_unchecked(req, b);
            check(r2.error == FetchError::BadUrl || r2.error == FetchError::NotBuilt,
                  "and the url guard runs before the handle is opened");
        }

        std::printf("\nnet/Observer -- the readings, without the network\n");
        {
            check(iface_read("").present == false,
                  "an unnamed interface reads as absent, not as an error");
            check(iface_read("delr_no_such_iface0").present == false,
                  "so does one that is not there");

            const IfaceReading lo = iface_read("lo");
            check(lo.present && lo.up && !lo.addresses.empty(),
                  "loopback is present, up, and has an address -- the one "
                  "interface every machine running this test has");

            check(bind_probe("").empty(), "no address, no bind");
            check(bind_probe("not-an-address").empty(), "nor from something unreadable");
            check(bind_probe("127.0.0.1") == "127.0.0.1",
                  "binding to loopback reports back what the kernel gave us");
            check(bind_probe("203.0.113.9").empty(),
                  "and binding to an address this machine does not have fails, "
                  "which is exactly what a dropped tunnel looks like");

            const auto names = iface_list();
            check(std::find(names.begin(), names.end(), "lo") != names.end(),
                  "the interface list finds loopback");
            check(std::adjacent_find(names.begin(), names.end()) == names.end(),
                  "and lists each interface once, however many families it has "
                  "-- a settings window showing 'lo, lo, eth0' is a settings "
                  "window nobody trusts");

            // The baseline is the one deliberately naked request in the
            // program, so its refusals are worth pinning down. All of these
            // return before a socket exists; nothing here opens one.
            // An ObserverConfig is built from the policy now, and a policy is
            // where the endpoints live. Built by hand it is EMPTY, which is the
            // direction everything in this subsystem fails in.
            check(ObserverConfig{}.echo_url.empty() && ObserverConfig{}.canary_url.empty(),
                  "an observer config built from nothing asks nothing");
            {
                EgressPolicy ep = mkpolicy();
                const ObserverConfig from_policy = observer_config(ep);
                check(from_policy.echo_url == ep.echo_url &&
                          from_policy.canary_url == ep.canary_url,
                      "and one built from a policy carries BOTH endpoints -- the "
                      "failure this exists to prevent is a caller that copies the "
                      "echo, forgets the canary, and turns the lookup check off "
                      "in one window and not the others");
            }

            ObserverConfig quiet = observer_config(mkpolicy());
            check(baseline_read("delr_no_such_iface0", quiet).address.empty(),
                  "no baseline from an interface that is not there");
            check(baseline_read("delr_no_such_iface0", quiet).resolver.empty(),
                  "and no resolver baseline either -- both halves ride the one "
                  "naked request and neither happens without an interface");
            check(!baseline_read("delr_no_such_iface0", quiet).notes.empty(),
                  "and it says so, in a sentence carrying no address");

            ObserverConfig nothing;   // both endpoints empty
            const BaselineResult none = baseline_read("lo", nothing);
            check(none.address.empty() && none.resolver.empty(),
                  "and none of either with nothing to ask");
            check(!none.notes.empty(), "which is said rather than returned silently");

            std::string text;
            check(routes_read(&text, tmp_path("delr_no_such_routes")) ==
                      ProbeReadings::RouteSource::Absent,
                  "a missing routing table is a kernel without v6, not a failure");

            const std::string rf = tmp_path("delr_selftest_routes");
            { std::ofstream o(rf); o << "00000000000000000000000000000000 00 "
                                        "00000000000000000000000000000000 00 "
                                        "00000000000000000000000000000000 "
                                        "00000400 00000000 00000000 00000003 wg0\n"; }
            text.clear();
            check(routes_read(&text, rf) == ProbeReadings::RouteSource::Text &&
                      !text.empty(),
                  "and a readable one comes back verbatim, for the core to judge");
            std::remove(rf.c_str());
        }
    }


    // ── where files live ─────────────────────────────────────────────────────
    // These functions read the environment, so the checks WRITE the
    // environment and put it back. That is why `paths` uses getenv rather than
    // g_get_user_data_dir: glib caches its answer on first call, and a check
    // that sets XDG_DATA_HOME would get the answer from before the check ran.
    {
        std::printf("\npaths (assets beside the program, state under XDG)\n");
        namespace P = delr::paths;

        struct Saved {
            const char* name; std::string val; bool had;
            explicit Saved(const char* n) : name(n) {
                const char* v = std::getenv(n);
                had = (v != nullptr);
                if (had) val = v;
            }
            ~Saved() {
                if (had) ::setenv(name, val.c_str(), 1); else ::unsetenv(name);
            }
        };
        Saved s_state("DELR_STATE"), s_xdg("XDG_DATA_HOME"), s_home("HOME"),
              s_cases("DELR_CASES"), s_egress("DELR_EGRESS"),
              s_roster("DELR_ROSTER"), s_rules("DELR_RULES"),
              s_assets("DELR_ASSETS"), s_statutes("DELR_STATUTES"),
              s_corrections("DELR_CORRECTIONS");
        for (const char* n : {"DELR_STATE", "XDG_DATA_HOME", "HOME",
                              "DELR_CASES", "DELR_EGRESS", "DELR_ROSTER",
                              "DELR_RULES", "DELR_ASSETS", "DELR_STATUTES",
                              "DELR_CORRECTIONS"})
            ::unsetenv(n);

        // The refusal, first, because it is the interesting one. With no home
        // of any kind there is no fourth guess that is not worse than saying
        // so -- the working directory is the bug this module removed.
        check(P::state_dir().empty(),
              "with no DELR_STATE, no XDG_DATA_HOME and no HOME there is no state dir");
        check(P::cases_file().empty() && P::egress_file().empty(),
              "and the state files are empty rather than relative to nowhere");
        std::string derr;
        check(!P::ensure_state_dir(&derr) && !derr.empty(),
              "ensure refuses, with a sentence rather than a silent false");

        ::setenv("HOME", "/home/nobody", 1);
        check(P::state_dir() == "/home/nobody/.local/share/delr",
              "HOME alone gives the XDG default location");
        check(P::cases_file() == "/home/nobody/.local/share/delr/cases.json",
              "and the caseload sits inside it");

        ::setenv("XDG_DATA_HOME", "/xdg", 1);
        check(P::state_dir() == "/xdg/delr", "XDG_DATA_HOME outranks HOME");
        ::setenv("DELR_STATE", "/override", 1);
        check(P::state_dir() == "/override", "and DELR_STATE outranks both");

        // Set-but-empty is not an answer. `DELR_CASES=` in a shell profile
        // would otherwise resolve to the empty path and every save would fail
        // at open() with nothing to read about why.
        ::setenv("DELR_STATE", "", 1);
        check(P::state_dir() == "/xdg/delr",
              "an empty variable is unset, not an empty path");
        ::unsetenv("DELR_STATE");

        ::setenv("DELR_CASES", "/tmp/somewhere/else.json", 1);
        check(P::cases_file() == "/tmp/somewhere/else.json",
              "a per-file override wins outright");
        check(P::egress_file() == "/xdg/delr/egress.json",
              "and moves only its own file, not its neighbours");
        ::unsetenv("DELR_CASES");

        // Assets are the OTHER kind of file and do not follow state anywhere.
        // The roster and the rules are downloaded, identical on every machine,
        // and belong in git; putting them under XDG would mean a user's home
        // holding a copy of something the repo already ships.
        ::setenv("DELR_ASSETS", "/opt/delr/data", 1);
        check(P::roster_file() == "/opt/delr/data/brokers.json" &&
                  P::rules_file() == "/opt/delr/data/pagerules.json",
              "assets resolve against the asset dir, not the state dir");
        // The third asset, and it follows the other two rather than the
        // profile. The law is the same on every machine in a jurisdiction;
        // WHICH row applies to this user is the personal bit, and that lives
        // on the profile under state.
        check(P::statutes_file() == "/opt/delr/data/statutes.json",
              "and the statutes are an asset, filed with them");
        check(P::corrections_file() == "/opt/delr/data/corrections.json",
              "and so are the corrections");
        ::setenv("XDG_DATA_HOME", "/elsewhere", 1);
        check(P::roster_file() == "/opt/delr/data/brokers.json",
              "and moving the state dir does not move them");
        ::unsetenv("DELR_ASSETS");

        // ── the migration ────────────────────────────────────────────────────
        const std::string mdir = tmp_path("delr_selftest_paths");
        std::error_code mec;
        std::filesystem::remove_all(mdir, mec);
        std::filesystem::create_directories(mdir + "/old", mec);
        std::filesystem::create_directories(mdir + "/new", mec);
        const std::string from = mdir + "/old/egress.json";
        const std::string to   = mdir + "/new/egress.json";

        check(P::migrate_one(from, to) == P::Migration::NothingToDo,
              "nothing to migrate when the legacy file is not there");

        { std::ofstream o(from); o << "{\"version\":1}\n"; }
        std::filesystem::permissions(
            from,
            std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
            std::filesystem::perm_options::replace, mec);
        check(P::migrate_one(from, to) == P::Migration::Moved,
              "a legacy file moves to the new location");
        check(!std::filesystem::exists(from),
              "and STOPS EXISTING at the old one -- a move that leaves a copy "
              "in the source tree has not fixed anything");
        check(std::filesystem::exists(to), "and is readable at the new one");
        // 0600 has to survive the move. Re-applying it afterwards would leave
        // a window in which naked_exit is on disk world-readable.
        const auto mperm = std::filesystem::status(to, mec).permissions();
        check((mperm & std::filesystem::perms::group_read) ==
                      std::filesystem::perms::none &&
                  (mperm & std::filesystem::perms::others_read) ==
                      std::filesystem::perms::none,
              "with its mode intact, so 0600 is never briefly not 0600");

        // Both present: the new one wins and the old one is LEFT. Deleting a
        // file the user might want is not recoverable, and this function does
        // not get to make that call quietly.
        { std::ofstream o(from); o << "{\"version\":1,\"older\":true}\n"; }
        check(P::migrate_one(from, to) == P::Migration::KeptTarget,
              "when both exist the new location wins");
        check(std::filesystem::exists(from),
              "and the older copy is left rather than deleted behind the user's back");
        std::filesystem::remove_all(mdir, mec);
    }


    // ── the registry importer ────────────────────────────────────────────────
    // A fixture rather than the real 337KB export: hermetic, and it can hold
    // the awkward shapes on purpose. Every oddity below was found in the 2025
    // file, including the non-breaking space in the first header.
    {
        std::printf("\ncsv parsing (as encountered, not as specified)\n");

        const std::string bom = "\xEF\xBB\xBF";
        const std::string fixture =
            bom + ",annotation band the agency writes for its own website,,,,\r\n"
            "Data broker name:,Data broker primary website:,"
            "Data broker primary contact email address:,"
            "Data Broker's primary website that contains details on how consumers can "
            "exercise their CA Consumer Privacy Act rights:,"
            "The data broker or any of its subsidiaries is regulated by the federal Fair "
            "Credit Reporting Act (FCRA):,"
            "The data broker collects consumers\xE2\x80\x99 precise geolocation: \r\n"
            "Alpha People Search,https://www.alpha.example,privacy@alpha.example,"
            "https://alpha.example/rights,No,Yes\r\n"
            "\"Beta, Inc. and its affiliates\",\"https://www.beta.example;\n"
            "https://www.betalookup.example; \nhttps://www.betaphone.example\","
            "privacy@beta.example,https://beta.example/rights,Yes,No\r\n"
            "Beta Screening LLC,https://www.beta.example,screening@beta.example,"
            "https://beta.example/rights,Yes,No\r\n"
            "Gamma Data,https://www.gamma.example,\"legal@gamma.example; "
            "second@gamma.example\",https://gamma.example/rights,No,No\r\n"
            "\"Delta \"\"The\"\" Co\",https://www.delta.example,privacy@delta.example,"
            "https://delta.example/rights,No,No";

        const CsvTable t = csv_parse(fixture);
        check(t.size() == 7, "every row is seen, including the last with no newline");
        check(t[1][0] == "Data broker name:",
              "the BOM is stripped rather than becoming part of the first header");
        check(t[3][1].find("betalookup") != std::string::npos,
              "a newline inside quotes stays inside the field");
        check(t[3][0] == "Beta, Inc. and its affiliates",
              "a comma inside quotes is not a column break");
        check(t[6][0] == "Delta \"The\" Co", "a doubled quote is one literal quote");

        std::printf("\nheader matching (text, never column index)\n");
        // The header the real file ships has a UTF-8 non-breaking space inside
        // it -- invisible everywhere, and it made the importer refuse the
        // state's own export until squash() started treating any non-ASCII
        // byte as a gap. This is that bug, pinned.
        std::string nbsp_fixture = fixture;
        const std::size_t at = nbsp_fixture.find("Data broker name:");
        nbsp_fixture.replace(at, 17, "Data broker\xC2\xA0name:");
        ImportReport nrep;
        const Roster nr = registry_parse(nbsp_fixture, nrep);
        check(nrep.failure.empty() && nr.size() == 5,
              "a non-breaking space inside a header does not hide the column");

        ImportReport srep;
        registry_parse("no,header,here\n1,2,3\n", srep);
        check(!srep.failure.empty(),
              "a file that is not the registry is refused, not half-read");

        std::printf("\nregistry rows become brokers\n");
        ImportReport rep;
        const Roster in = registry_parse(fixture, rep);
        check(rep.failure.empty(), "the fixture parses");
        check(rep.rows_read == 5 && in.size() == 5, "one entry per registrant");
        check(rep.rows_skipped == 0, "no registrant is dropped");

        const Broker* beta = nullptr;
        for (const auto& b : in) if (b.name.rfind("Beta,", 0) == 0) beta = &b;
        check(beta != nullptr && beta->hosts.size() == 3,
              "a registrant filing three domains in one cell gets three hosts");
        check(rep.multi_host_rows == 1, "and is counted as publishing under more than one");
        check(beta != nullptr && beta->site == "https://www.beta.example",
              "the first filed URL is the display homepage");

        // The sibling filer. Beta Screening is a separate company at Beta's
        // domain, and dropping it would delete a registrant that receives its
        // own requests at its own address.
        const Broker* screen = nullptr;
        for (const auto& b : in) if (b.name.rfind("Beta Screening", 0) == 0) screen = &b;
        check(screen != nullptr, "a registrant whose only domain is taken is still listed");
        check(screen != nullptr && screen->hosts.empty(),
              "with no host of its own, so the first filer keeps the match");
        check(rep.shared_host_rows == 1, "and the sharing is reported rather than silent");
        check(screen != nullptr && screen->opt_out_email == "screening@beta.example",
              "and remains contactable at its own address");

        const Broker* gamma = nullptr;
        for (const auto& b : in) if (b.name == "Gamma Data") gamma = &b;
        check(gamma != nullptr && gamma->opt_out_email == "legal@gamma.example",
              "two addresses in one cell yields the first, not a string with a "
              "semicolon in it");

        check(in[0].method == Method::Email,
              "method is email: it is the channel that works from any state");
        check(!in[0].opt_out_url.empty(), "and the rights URL rides along regardless");
        check(in[0].ca_registered, "every row of this file is a CA registrant");
        check(in[0].collects_geo && !in[0].fcra_regulated,
              "the two declared flags are read from their own columns");
        check(beta != nullptr && beta->fcra_regulated,
              "the FCRA declaration is read, not one of the four follow-up columns");
        check(roster_validate(in).empty(), "the imported roster validates");

        std::printf("\nids (stable across a refresh, or cases orphan)\n");
        check(in[0].id == "alpha", "an id is the domain stem, not the TLD");
        check(screen != nullptr && !screen->id.empty() && screen->id != beta->id,
              "two registrants at one domain do not collide on one id");
        std::vector<std::string> taken{"acme"};
        check(mint_id("acme.com", "Acme Two LLC", taken) == "acme-acme-two-llc",
              "a collision is broken by the registrant's name, which reads in a log");
        taken.push_back("acme-acme-two-llc");
        check(mint_id("acme.com", "Acme Two LLC", taken) == "acme-2",
              "and by an ordinal when the names are identical too");

        std::printf("\nsplitting a cell full of URLs\n");
        check(split_urls("https://a.example; \nhttps://b.example").size() == 2,
              "semicolons and newlines both separate");
        check(split_urls("https://a.example\nhttps://b.example").size() == 2,
              "and so does a bare newline with no punctuation");
        check(split_urls("   ").empty(), "an empty cell yields nothing");
        check(import_host_of("https://www.Alpha.example/x") == "alpha.example",
              "hosts are minted in the SAME normal form the matcher compares");

        std::printf("\nmerge (the second run is the one that can do damage)\n");
        Roster hand;
        Broker drop;
        drop.id = "calprivacy-drop";
        drop.name = "California DROP";
        drop.site = "https://privacy.ca.gov/data-brokers/";
        drop.method = Method::Drop;
        drop.notes = "hand written";
        hand.push_back(drop);

        ImportReport m1;
        const Roster first = roster_merge(hand, in, m1);
        check(first.size() == 6, "the hand-written entry and every registrant survive");
        check(m1.merged_new == 5 && m1.merged_kept == 1,
              "an entry this registry does not mention is KEPT, never deleted");

        ImportReport m2;
        const Roster second = roster_merge(first, in, m2);
        check(m2.merged_new == 0 && m2.merged_updated == 5,
              "re-importing the same file adds nothing -- it updates in place");
        check(m2.merged_renamed == 0, "and renames nothing");
        check(second.size() == first.size(), "so the roster does not grow every year");

        bool ids_held = second.size() == first.size();
        for (std::size_t i = 0; ids_held && i < first.size(); ++i)
            ids_held = first[i].id == second[i].id;
        check(ids_held,
              "every id survives the refresh -- a re-minted id orphans every case "
              "filed against that broker");

        // The rename. A registrant filing under a new legal name is the exact
        // case that must NOT mint a new id.
        Roster renamed = in;
        renamed[0].name = "Alpha People Search LLC";
        ImportReport m3;
        const Roster after = roster_merge(first, renamed, m3);
        check(m3.merged_renamed == 1 && m3.merged_new == 0,
              "a renamed registrant is matched by host, not by name");
        const Broker* still = roster_find(after, "alpha");
        check(still != nullptr && still->name == "Alpha People Search LLC",
              "so the id holds while the name updates");

        // Human fields are the human's. The state does not know them and a
        // refresh must not blank them.
        Roster annotated = first;
        for (auto& b : annotated)
            if (b.id == "alpha") { b.notes = "wants a photo ID"; b.requires_id = true;
                                   b.recheck_days = 90; }
        ImportReport m4;
        const Roster kept = roster_merge(annotated, in, m4);
        const Broker* a2 = roster_find(kept, "alpha");
        check(a2 != nullptr && a2->notes == "wants a photo ID" && a2->requires_id &&
                  a2->recheck_days == 90,
              "notes, requires_id and recheck_days survive a refresh untouched");

        // A roster written before Broker::hosts existed has everything in
        // `site`. It must be adopted by its registry row rather than duplicated.
        Roster legacy;
        Broker old;
        old.id = "alpha-legacy";
        old.name = "Alpha";
        old.site = "https://alpha.example";
        old.method = Method::Web;
        old.opt_out_url = "https://alpha.example/optout";
        legacy.push_back(old);
        ImportReport m5;
        const Roster upgraded = roster_merge(legacy, in, m5);
        check(m5.merged_new == 4 && m5.merged_updated == 1,
              "a pre-hosts entry is adopted by its registry row, not duplicated");
        const Broker* up = roster_find(upgraded, "alpha-legacy");
        check(up != nullptr && up->hosts.size() == 1,
              "and gains the host list it never had, keeping its own id");

        // ── what the 2026 file broke ─────────────────────────────────────────
        std::printf("\nmerge across years (who is who when the file is reordered)\n");
        const auto reg = [](const char* name, std::vector<std::string> hosts,
                            const char* mail) {
            Broker b;
            b.name = name;
            b.hosts = std::move(hosts);
            b.site = "https://" + (b.hosts.empty() ? std::string("shared.example")
                                                   : b.hosts.front());
            b.method = Method::Email;
            b.opt_out_email = mail;
            b.ca_registered = true;
            return b;
        };
        Broker platform = drop;
        platform.ca_registered = true;
        ImportReport y0;
        const Roster last = roster_merge(
            {platform}, {reg("Nielsen Co", {"shared.example"}, "n@shared.example"),
                     reg("Exelate Inc.", {}, "x@shared.example"),
                     reg("Moved LLC", {"before.example"}, "p@before.example"),
                     reg("Bought, Inc.", {"bought.example"}, "p@bought.example"),
                     reg("Buyer Inc", {"buyer.example"}, "p@buyer.example"),
                     reg("Old Name LLC", {"same.example"}, "p@same.example")}, y0);
        const auto id_of = [](const Roster& ro, const std::string& name) {
            for (const auto& b : ro) if (b.name == name) return b.id;
            return std::string("(absent)");
        };
        ImportReport y1;
        const Roster next = roster_merge(
            last, {reg("eXelate, Inc.", {"shared.example"}, "x@shared.example"),
                   reg("Nielsen Co", {}, "n@shared.example"),
                   reg("Moved, LLC", {"after.example"}, "p@after.example"),
                   reg("Buyer Inc", {"buyer.example", "bought.example"}, "p@buyer.example"),
                   reg("New Name Inc", {"same.example"}, "p@same.example")}, y1);
        check(id_of(next, "Nielsen Co") == id_of(last, "Nielsen Co") &&
                  id_of(next, "eXelate, Inc.") == id_of(last, "Exelate Inc."),
              "siblings filed in a new order keep their own ids -- a case must not "
              "change companies because a row moved");
        const Broker* went = roster_find(next, id_of(last, "Moved LLC"));
        check(went != nullptr && went->hosts ==
                  std::vector<std::string>({"before.example", "after.example"}),
              "a company that moves domain is updated, not added twice, and keeps both");
        check(id_of(next, "New Name Inc") == id_of(last, "Old Name LLC"),
              "a renamed one is still found by its domain");
        check(y1.merged_new == 0 && y1.merged_updated == 5, "so nothing here is new");
        check(roster_validate(next).empty(),
              "a buyer filing a domain it bought does not leave two owners");
        check(broker_for_url(next, "https://bought.example/x")->name == "Bought, Inc.",
              "the entry that had the domain keeps it");
        const Broker* gone = roster_find(next, id_of(last, "Bought, Inc."));
        check(gone != nullptr && !gone->ca_registered &&
                  gone->opt_out_email == "p@bought.example",
              "a company no longer filing is kept whole, minus the claim that it files");
        check(roster_find(next, "calprivacy-drop")->ca_registered,
              "and the state's own platform is not a registrant that lapsed");

        std::printf("\nthe 2026 form\n");
        ImportReport f26;
        const Roster r26 = registry_parse(
            "Broker ID,Data broker name:,Data broker primary website:,"
            "Data broker primary contact email address:,"
            "\"Data broker's primary website that contains details on how consumers can "
            "exercise their CA Consumer Privacy rights:\","
            "Data broker collects consumers' precise geolocation,"
            "The data broker or any of its subsidiaries is regulated by the federal Fair "
            "Credit Reporting Act\n"
            "1000,Alpha,www.alpha.example,p@alpha.example,"
            "https://alpha.example/a; https://alpha.example/b,Yes,No\n"
            "1001,Beta,www.beta.example,p@beta.example,www.beta.example,No,Yes\n", f26);
        check(r26.size() == 2 && f26.notes.empty(), "every column is found under its new title");
        check(r26.size() == 2 && r26[0].opt_out_url == "https://alpha.example/a",
              "two rights pages in one cell yield one link, not a string with both");
        check(r26.size() == 2 && r26[1].opt_out_url == "https://www.beta.example",
              "and a bare www. gains the scheme that makes it a link");

        std::printf("\nmatching, which is what the host list is FOR\n");
        const Roster r = first;
        const Broker* hit = broker_for_url(r, "https://www.betalookup.example/John-Smith/TN");
        check(hit != nullptr && hit->name.rfind("Beta,", 0) == 0,
              "a listing on a registrant's OTHER domain matches that registrant");
        check(broker_for_url(r, "https://search.betaphone.example/x") != nullptr,
              "and so does a subdomain of one");
        check(broker_for_url(r, "https://notbeta.example/x") == nullptr,
              "while a host that merely ends the same way does not");

        std::printf("\nvalidation guards the lookup table\n");
        Roster dup = in;
        dup[0].hosts.push_back(dup[1].hosts.front());
        check(!roster_validate(dup).empty(),
              "two entries claiming one host is caught -- otherwise the match is "
              "decided by roster order");
        Roster badhost = in;
        badhost[0].hosts.push_back("https://alpha.example/x");
        check(!roster_validate(badhost).empty(),
              "a URL where a bare hostname belongs is caught, not left to never match");

        // ── corrections ──────────────────────────────────────────────────────
        std::printf("\ncorrections (a filed address that is the wrong one)\n");
        const std::string filed = roster_find(first, "alpha")->opt_out_email;
        Correction web;
        web.broker_id      = "alpha";
        web.replaces_email = filed;
        web.method         = Method::Web;
        web.opt_out_url    = "https://alpha.example/form";
        web.basis          = Basis::Company;
        web.source         = "https://alpha.example/privacy";
        web.reviewed       = "2026-12-27";
        check(corrections_validate({web}).empty(), "a complete correction validates clean");

        CorrectionReport c1;
        const Roster fixed = corrections_apply(first, {web}, &c1);
        const Broker* fa = roster_find(fixed, "alpha");
        check(c1.applied.size() == 1 && fa->method == Method::Web &&
                  fa->opt_out_url == "https://alpha.example/form",
              "a web correction moves the broker to its form");
        check(compose_channel(*fa) == Method::Web && fa->opt_out_email.empty(),
              "and withdraws the filed address, so no request falls back to it");
        check(roster_validate(fixed).empty(), "the corrected roster validates");
        check(roster_find(first, "alpha")->opt_out_email == filed,
              "the roster it was given is untouched -- this is an overlay");

        // The reason the module exists, both halves of it.
        ImportReport m6;
        const Roster reimported = roster_merge(fixed, in, m6);
        check(roster_find(reimported, "alpha")->opt_out_email == filed,
              "an import DOES undo a fix saved into the roster");
        ImportReport m7;
        CorrectionReport c2;
        const Roster again = corrections_apply(roster_merge(first, in, m7), {web}, &c2);
        check(c2.applied.size() == 1 && roster_find(again, "alpha")->method == Method::Web,
              "and laying it over afterwards survives one");

        Roster refiled = in;
        refiled[0].opt_out_email = "new@alpha.example";
        ImportReport m8;
        CorrectionReport c3;
        const Roster moved = corrections_apply(roster_merge(first, refiled, m8), {web}, &c3);
        check(c3.applied.empty() && c3.superseded.size() == 1 &&
                  roster_find(moved, "alpha")->opt_out_email == "new@alpha.example",
              "a company that refiles outranks a correction to its old filing");

        Correction mail = web;
        mail.method        = Method::Email;
        mail.opt_out_url.clear();
        mail.opt_out_email = "removals@alpha.example";
        const Roster mailed = corrections_apply(first, {mail});
        check(roster_find(mailed, "alpha")->opt_out_email == "removals@alpha.example" &&
                  roster_find(mailed, "alpha")->opt_out_url ==
                      roster_find(first, "alpha")->opt_out_url,
              "an email correction with no url keeps the roster's");

        Correction folded;
        folded.broker_id = "alpha"; folded.replaces_email = filed; folded.closed = true;
        folded.basis = Basis::Company; folded.source = "https://alpha.example/privacy";
        folded.reviewed = "2026-12-28";
        const Roster shut = corrections_apply(first, {folded});
        const Broker* sa = roster_find(shut, "alpha");
        check(corrections_validate({folded}).empty() && sa->closed &&
                  sa->opt_out_email.empty() && sa->opt_out_url.empty() &&
                  compose_channel(*sa) == Method::Unknown,
              "a closed company keeps its row and loses every channel");
        check(roster_validate(shut).empty(),
              "which is not a roster problem, unlike a method nobody knows");
        Correction halffolded = folded;
        halffolded.opt_out_url = "https://alpha.example/form";
        check(!corrections_validate({halffolded}).empty(),
              "closed and still reachable is a contradiction");
        const std::string rf = tmp_path("delr_selftest_closed.json");
        check(roster_save(rf, shut) && roster_find(roster_load(rf), "alpha")->closed,
              "and closed survives a round trip");
        std::remove(rf.c_str());

        Correction ghost = web;
        ghost.broker_id = "nobody";
        CorrectionReport c4;
        corrections_apply(first, {ghost}, &c4);
        check(c4.unknown.size() == 1, "a correction for a broker nobody has is reported");

        Correction nourl = web;
        nourl.opt_out_url.clear();
        CorrectionReport c5;
        const Roster unhurt = corrections_apply(first, {nourl}, &c5);
        check(!corrections_validate({nourl}).empty() && c5.applied.empty() &&
                  roster_find(unhurt, "alpha")->opt_out_email == filed,
              "a malformed one is caught and cannot leave a broker unreachable");
        Correction nosource = web;
        nosource.source.clear();
        nosource.basis = Basis::Unknown;
        nosource.reviewed = "last week";
        check(corrections_validate({nosource}).size() == 3,
              "who says so, where, and when are all required");
        check(corrections_validate({web, mail}).size() == 1,
              "two corrections for one broker is caught");

        std::string cferr;
        check(corrections_load(tmp_path("delr_no_such_file.json"), &cferr).empty() &&
                  cferr.empty(),
              "an absent corrections file is not an error");
        const std::string cf = tmp_path("delr_selftest_corrections.json");
        { std::ofstream o(cf);
          o << R"({"corrections":[{"broker_id":"alpha","replaces_email":"a@x.example",)"
               R"("method":"email","opt_out_email":"b@x.example","basis":"reported",)"
               R"("source":"https://x.example","reviewed":"2026-12-27"}]})"; }
        const Corrections read = corrections_load(cf, &cferr);
        check(read.size() == 1 && cferr.empty() && corrections_validate(read).empty() &&
                  read[0].basis == Basis::Reported && read[0].method == Method::Email,
              "a corrections file reads back field for field");
        { std::ofstream o(cf); o << R"({"corrections":[{"broker_id":7}]})"; }
        check(corrections_load(cf, &cferr).empty() && !cferr.empty(),
              "a field of the wrong type is an error, not a crash");
        std::remove(cf.c_str());
    }

    // ── core/Profile -- table four ───────────────────────────────────────────
    {
        std::printf("\ncore/Profile -- parsing what the user typed\n");

        // One term per line, and everything the surface would otherwise have
        // had an opinion about happens HERE.
        const std::vector<std::string> t = terms_parse(
            "  John Smith \n\njohn  smith\nJOHN SMITH\nJane Smith\n   \n");
        check(t.size() == 2, "blank lines and duplicates collapse; two terms survive");
        check(t.front() == "John Smith",
              "the first spelling is the one kept -- order is the user's");
        check(terms_parse("a\tb\n  c   d  ") ==
                  (std::vector<std::string>{"a b", "c d"}),
              "inner whitespace collapses, so a term pasted from a web page "
              "compares equal to the same term typed");
        check(terms_join(t) == "John Smith\nJane Smith",
              "and the join is the inverse, so the box repaints what it parsed");
        check(terms_parse(terms_join(t)) == t, "round trip");

        std::printf("\nphones become the forms a page PRINTS\n");
        check(phone_digits("(615) 555-0100") == "6155550100", "punctuation is not a phone number");
        check(phone_digits("+1 615 555 0100") == "6155550100", "nor is a country code");
        check(phone_digits("555-0100") == "5550100", "seven digits is still a phone");
        check(phone_digits("12") .empty(), "two is not");
        const std::vector<std::string> v = phone_variants("6155550100");
        auto has = [&](const std::string& s) {
            return std::find(v.begin(), v.end(), s) != v.end();
        };
        check(has("6155550100") && has("615-555-0100") && has("(615) 555-0100"),
              "one number yields the bare, dashed and parenthesised forms");
        check(v.size() >= 6, "and the rest of the closed set with them");
        check(phone_variants("").empty(), "nothing in, nothing out");

        std::printf("\nwhat may be used to confirm a page is yours\n");
        check(needle_usable("Ng"), "a two-letter surname is a real name and a real needle");
        check(!needle_usable("J"), "a middle initial matches the whole internet");
        check(!needle_usable("1984"), "and so does a four-digit year -- every copyright line");
        check(needle_usable("37211"), "a zip is the shortest number that is about a person");
        check(!needle_usable("  "), "whitespace is not a term");

        Profile p;
        p.full_name = "John Smith";
        p.also_known_as = {"Jack Smith"};
        p.emails = {"john@example.com", "jsmith@work.example.com"};
        p.contact_email = "john@example.com";
        p.phones = {"(615) 555-0100"};
        p.usernames = {"jsmith77"};
        p.places = {"Nashville, TN"};
        p.birth_year = 1984;

        const PageNeedles n = needles_for(p);
        auto needled = [&](const std::string& s) {
            return std::find(n.terms.begin(), n.terms.end(), s) != n.terms.end();
        };
        check(needled("John Smith") && needled("Jack Smith") && needled("jsmith77")
                  && needled("Nashville, TN"),
              "names, aliases, usernames and places all become needles");
        check(needled("615-555-0100"),
              "and a phone arrives as the string a page would print");
        check(!needled("john@example.com"),
              "an email does NOT -- brokers mask them, so the needle could not "
              "match a page that really is yours");
        check(!needled("1984"),
              "and neither does a birth year: it disambiguates for a reader, "
              "not for a substring matcher");
        check(!n.require_all,
              "ANY, because a listing that omits your city is still your listing");

        std::printf("\nthe needles reach page_check, which is the point of all this\n");
        PageRule r;
        r.broker_id = "beta";
        r.fingerprint = {"Beta Lookup"};
        r.present     = {"View full report"};
        r.absent      = {"No results found"};
        r.needs_needle    = true;
        const std::string mine =
            "<html><body>Beta Lookup -- View full report for John Smith of "
            "Nashville, TN</body></html>";
        const std::string other =
            "<html><body>Beta Lookup -- View full report for Alice Jones of "
            "Portland, OR</body></html>";
        check(page_check(&r, 200, mine, n) == PageVerdict::Present,
              "a page carrying the profile's name confirms the listing");
        check(page_check(&r, 200, other, n) == PageVerdict::NeedleAbsent,
              "and one carrying somebody else's does not");
        check(page_check(&r, 200, mine, needles_for(Profile{}))
                  == PageVerdict::NoNeedles,
              "an EMPTY profile still yields NoNeedles -- which is what every "
              "check has done since s8, and is why this table exists");
        const std::string phoned =
            "<html><body>Beta Lookup -- View full report -- (615) 555-0100"
            "</body></html>";
        check(page_check(&r, 200, phoned, n) == PageVerdict::Present,
              "a page that prints only the phone number, formatted, still matches");

        std::printf("\nvalidation, and the invariant that keeps filing honest\n");
        check(profile_validate(p).empty(), "a well-formed profile has nothing to say");
        Profile bad = p;
        bad.contact_email = "elsewhere@example.com";
        check(!profile_validate(bad).empty(),
              "an opt-out cannot be filed from an address the profile never listed");
        bad = p; bad.emails.push_back("not an address");
        check(!profile_validate(bad).empty(), "an email without an @ is caught");
        bad = p; bad.birth_year = 84;
        check(!profile_validate(bad).empty(), "and a two-digit year");
        bad = p; bad.phones.push_back("abc");
        check(!profile_validate(bad).empty(), "and a phone with no digits in it");
        bad = p; bad.places.push_back("nashville, tn");
        check(!profile_validate(bad).empty(),
              "a hand-edited file listing one place twice is reported");

        std::printf("\nnothing about a profile reaches a log\n");
        const std::string ref = profile_log_ref(p);
        bool leaked = false;
        for (const char* pii : {"John", "Smith", "jsmith77", "Nashville",
                                "example.com", "555", "1984"})
            if (ref.find(pii) != std::string::npos) leaked = true;
        check(!leaked, "log_ref carries counts and not one character of the person");
        check(ref.find("needles") != std::string::npos,
              "while still saying enough to debug with");
        const std::string sum = profile_summary(p);
        check(sum.find("Smith") == std::string::npos,
              "and the window's summary line is counts too");
        check(profile_summary(Profile{}).find("No profile") != std::string::npos,
              "an empty profile says so plainly rather than showing a zero");

        std::printf("\nthe pump\n");
        check(profile_is_empty(Profile{}), "a default profile is empty");
        check(!profile_is_empty(p), "and a filled one is not");
        const std::string f = tmp_path("delr_profile_test.json");
        std::filesystem::remove(f);
        std::string err = "x";
        const Profile missing = profile_load(f, &err);
        check(profile_is_empty(missing) && err.empty(),
              "a missing file is a first run, not an error");
        check(profile_save(f, p), "save writes");
        const Profile back = profile_load(f, &err);
        check(err.empty() && back.full_name == p.full_name
                  && back.emails == p.emails && back.phones == p.phones
                  && back.places == p.places && back.usernames == p.usernames
                  && back.also_known_as == p.also_known_as
                  && back.birth_year == p.birth_year
                  && back.contact_email == p.contact_email,
              "and every field comes back the way it went in");
        check(needles_for(back).terms == n.terms,
              "so the needles a reload derives are the needles the write had");
        {
            // The one property that matters more than the content: this file
            // holds the person, and it may not be readable by anyone else.
            const auto mode = std::filesystem::status(f).permissions();
            check((mode & (std::filesystem::perms::group_all
                           | std::filesystem::perms::others_all))
                      == std::filesystem::perms::none,
                  "and the file is 0600 -- no group, no other");
        }
        {
            std::ofstream junk(f, std::ios::trunc);
            junk << "{ not json";
        }
        err.clear();
        check(profile_is_empty(profile_load(f, &err)) && !err.empty(),
              "malformed JSON yields an empty profile AND says why");
        std::filesystem::remove(f);

        std::printf("\nresidency -- the field that is not a search term\n");
        {
            Profile p;
            p.full_name = "Jane Q Public";
            p.residency = "US-TN";
            check(needle_count(p) == needle_count([&]{
                      Profile q = p; q.residency.clear(); return q; }()),
                  "residency adds no needles -- it is not a thing to look for");

            Profile bad = p; bad.residency = "Tennessee";
            check(!profile_validate(bad).empty(),
                  "a malformed residency is complained about, not swallowed");
            Profile none = p; none.residency.clear();
            check(profile_validate(none).empty(),
                  "and a blank one is legal, permanently");

            check(profile_log_ref(p).find("TN") == std::string::npos,
                  "the log ref does not carry where you live");

            const std::string f = tmp_path("delr_selftest_residency.json");
            std::filesystem::remove(f);
            check(profile_save(f, p), "it writes");
            check(profile_load(f).residency == "US-TN", "and round-trips");
            {
                // Hand-edited files happen, and a bare "tn" has to join to the
                // statute table like every other value.
                std::ofstream hand(f);
                hand << R"({"profile":{"full_name":"Jane Q Public",)"
                        R"("residency":"tn"}})" << "\n";
            }
            check(profile_load(f).residency == "US-TN",
                  "a hand-edited bare state normalises on the way in");
            std::filesystem::remove(f);
        }

        std::printf("\npaths\n");
        check(delr::paths::profile_file().find("profile.json") != std::string::npos,
              "the profile lives beside the caseload, under state");
        check(delr::paths::profile_file() != delr::paths::cases_file(),
              "and not on top of it");
    }

    // ── core/Journal -- table five: what this program DID, and when ──────────
    {
        std::printf("\n\ncore/Journal -- the run history the case could not hold\n");

        check(std::string(kind_name(Kind::Checked)) == "checked"
                  && kind_from("checked") == Kind::Checked
                  && kind_from("opened") == Kind::Opened
                  && kind_from("declined") == Kind::Declined
                  && kind_from("changed") == Kind::Changed
                  && kind_from("filed") == Kind::Filed,
              "every kind round-trips through its name");
        // s16 wrote this check with "filed" as the stand-in for a label no
        // binary understood, and s17 understands it. The property was never
        // about that word -- it is about ANY word this binary does not know --
        // so the example moves and the property stays. It will move again.
        check(kind_from("amended") == Kind::Other,
              "and a kind from a newer delr lands as Other rather than nowhere");

        std::printf("\nthe builders read the case, not a second opinion\n");
        {
            Case k = mkcase("c1", "spokeo");
            const Entry o = entry_opened(k, "2026-02-01");
            check(o.kind == Kind::Opened && o.case_id == "c1"
                      && o.broker_id == "spokeo" && o.date == "2026-02-01",
                  "opening a case records the case and the day");
            check(o.outcome == Outcome::Never && o.reason == Reason::None,
                  "and claims nothing about a check that has not happened");

            k = apply_check(k, Outcome::Indeterminate, Reason::EgressBlocked,
                            "2026-03-01", 3);
            const Entry c = entry_checked(k, "2026-03-01");
            check(c.kind == Kind::Checked && c.outcome == Outcome::Indeterminate
                      && c.reason == Reason::EgressBlocked,
                  "a checked entry carries the outcome the case just took");

            const Entry d = entry_declined(k, Reason::NoTunnel, "2026-03-02");
            check(d.kind == Kind::Declined && d.reason == Reason::NoTunnel,
                  "a decline carries why nothing left this machine");
            check(d.outcome == Outcome::Never,
                  "and NO outcome -- a decline is not a failed look, it is no look");

            Case r = k;
            r.provenance = Provenance::SelfVerified;
            const Entry ch = entry_changed(r, Status::Found, Status::Removed,
                                           "2026-04-01");
            check(ch.kind == Kind::Changed && ch.from == Status::Found
                      && ch.to == Status::Removed
                      && ch.provenance == Provenance::SelfVerified,
                  "a change carries the transition AND who says so");
            const Entry rel = entry_changed(r, Status::Removed, Status::Relisted,
                                            "2026-05-01", "c1-2");
            check(rel.other_id == "c1-2",
                  "and a relist points at its successor -- one event, two rows");
        }

        std::printf("\nnothing about an entry reaches a log\n");
        {
            Entry e = entry_checked(mkcase("c1", "spokeo"), "2026-03-01");
            e.seq = 7;
            const std::string ref = log_ref(e);
            check(ref == "entry:7/checked@c1", "the ref is seq, kind and case id");
            check(ref.find("spokeo") == std::string::npos
                      && ref.find("2026") == std::string::npos
                      && ref.find("https") == std::string::npos,
                  "and carries no broker, no date and no url");
        }

        std::printf("\nthe queries a snapshot cannot answer\n");
        {
            Journal j;
            std::int64_t n = 1;
            const auto push = [&](Entry e) { e.seq = n++; j.push_back(e); };

            Case a = mkcase("a", "spokeo");
            push(entry_opened(a, "2026-01-01"));
            a = apply_check(a, Outcome::Listed, Reason::None, "2026-01-10", 45);
            push(entry_checked(a, "2026-01-10"));
            a = apply_check(a, Outcome::Indeterminate, Reason::EgressBlocked,
                            "2026-02-01", 3);
            push(entry_checked(a, "2026-02-01"));
            push(entry_declined(a, Reason::NoTunnel, "2026-02-05"));
            a = apply_check(a, Outcome::Indeterminate, Reason::EgressBlocked,
                            "2026-02-20", 3);
            push(entry_checked(a, "2026-02-20"));

            Case b = mkcase("b", "acxiom");
            push(entry_opened(b, "2026-01-03"));

            check(journal_for_case(j, "a").size() == 5,
                  "a case's own history comes back, and only its own");
            check(journal_for_case(j, "nobody").empty(),
                  "and an unknown case has no history rather than everyone's");
            check(journal_for_case(j, "").empty(),
                  "an empty id matches nothing -- it is not a wildcard");

            check(journal_last(j, "a", Kind::Checked)->date == "2026-02-20",
                  "the last check is the last one, not the first");
            check(journal_first(j, "a", Kind::Checked)->date == "2026-01-10",
                  "and the first is the first -- the one a deadline runs from");
            check(journal_last(j, "b", Kind::Checked) == nullptr,
                  "a case that has never been checked says so with a null");
            check(journal_last(j, "a", Kind::Other) == nullptr,
                  "the last entry of a kind we do not understand is not a question");

            check(journal_since(j, "2026-02-01").size() == 3,
                  "since a date means on or after it");
            check(journal_since(j, "not-a-date").empty(),
                  "and a malformed filter yields NOTHING, never everything");

            std::printf("\nhow long has this broker been refusing us\n");
            check(journal_walled_since(j, "a") == "2026-02-01",
                  "the current run of walls starts where it started");
            check(journal_walled_since(j, "b").empty(),
                  "a case that was never walled has no such date");

            // The decline sat in the middle of the run. Our own tunnel being
            // down is not evidence about the broker, so it neither broke the
            // run nor started it -- the same reason apply_egress_refusal
            // leaves the failure streak alone.
            check(journal_walled_since(j, "a") != "2026-02-05",
                  "and our own outage does not restart the broker's clock");

            {
                Journal k = j;
                Case c = mkcase("a", "spokeo");
                c = apply_check(c, Outcome::NotFound, Reason::None, "2026-03-01", 45);
                Entry clean = entry_checked(c, "2026-03-01");
                clean.seq = 99;
                k.push_back(clean);
                check(journal_walled_since(k, "a").empty(),
                      "a clean look ends the run -- the wall is over, not older");

                Case d = mkcase("a", "spokeo");
                d = apply_check(d, Outcome::Indeterminate, Reason::Blocked,
                                "2026-03-10", 3);
                Entry again = entry_checked(d, "2026-03-10");
                again.seq = 100;
                k.push_back(again);
                check(journal_walled_since(k, "a") == "2026-03-10",
                      "and a new wall after it is a NEW run, not the old one resumed");
            }

            check(reason_is_wall(Reason::Blocked) && reason_is_wall(Reason::EgressBlocked)
                      && reason_is_wall(Reason::ClientBlocked)
                      && reason_is_wall(Reason::NoListingPage),
                  "all four walls count as walls, unattributed included");
            check(!reason_is_wall(Reason::NoRule) && !reason_is_wall(Reason::NoTunnel)
                      && !reason_is_wall(Reason::PageUnreadable),
                  "and none of our own bugs is allowed to look like one");

            std::printf("\nthe honest denominator\n");
            const Tally t = journal_tally(j, "a");
            check(t.checked == 3, "three fetches ran");
            check(t.declined == 1, "one act sent nothing");
            check(t.clean == 1, "and only one of them actually saw the page");
            check(t.walled == 2, "two were the far end refusing");
            check(journal_tally(j).checked == 3,
                  "an empty id tallies the whole journal rather than nothing");
        }

        std::printf("\nvalidation, after the fact and never instead of it\n");
        {
            Journal j;
            Case k = mkcase("a", "spokeo");
            Entry e1 = entry_opened(k, "2026-01-01"); e1.seq = 1;
            k = apply_check(k, Outcome::Listed, Reason::None, "2026-01-10", 45);
            Entry e2 = entry_checked(k, "2026-01-10"); e2.seq = 2;
            j = {e1, e2};
            check(journal_validate(j).empty(), "a well-formed journal has nothing to say");

            Journal back = j; back[1].seq = 1;
            check(!journal_validate(back).empty(), "a seq that does not increase is caught");

            Journal dated = j; dated[1].date = "2025-12-01";
            check(!journal_validate(dated).empty(), "and a date that goes backwards");

            Journal noreason = j;
            noreason[1].outcome = Outcome::Indeterminate;
            noreason[1].reason  = Reason::None;
            check(!journal_validate(noreason).empty(),
                  "an indeterminate without a reason -- the same invariant Case guards");

            Journal spurious = j; spurious[1].reason = Reason::Blocked;
            check(!journal_validate(spurious).empty(),
                  "and a reason on an outcome that was not indeterminate");

            Journal nodecl = j;
            nodecl[1].kind = Kind::Declined;
            nodecl[1].outcome = Outcome::Never;
            nodecl[1].reason = Reason::None;
            check(!journal_validate(nodecl).empty(), "a decline with no reason is caught");

            Journal nomove = j;
            nomove[1].kind = Kind::Changed;
            nomove[1].outcome = Outcome::Never;
            nomove[1].from = Status::Found;
            nomove[1].to   = Status::Found;
            check(!journal_validate(nomove).empty(),
                  "and a change to what it already was is not a change");

            Journal orphan = j; orphan[1].case_id.clear();
            check(!journal_validate(orphan).empty(), "an entry about no case is caught");
        }

        std::printf("\nthe pump -- append-only, and line-tolerant on purpose\n");
        {
            const std::string f = tmp_path("delr_journal_test.ndjson");
            std::filesystem::remove(f);

            std::string err;
            int skipped = 0;
            check(journal_load(f, &err, &skipped).empty() && err.empty(),
                  "a missing file is a first run, not an error");

            Case k = mkcase("a", "spokeo");
            Entry e1 = entry_opened(k, "2026-01-01");
            check(journal_record(f, e1) && e1.seq == 1,
                  "the first entry lands and takes seq 1");

            k = apply_check(k, Outcome::Indeterminate, Reason::ClientBlocked,
                            "2026-01-10", 3);
            Entry e2 = entry_checked(k, "2026-01-10");
            check(journal_record(f, e2) && e2.seq == 2,
                  "and the next one takes the next seq without being told");

            Journal j = journal_load(f, &err, &skipped);
            check(err.empty() && skipped == 0 && j.size() == 2,
                  "both come back, in order, with nothing skipped");
            check(j[0].kind == Kind::Opened && j[1].kind == Kind::Checked
                      && j[1].reason == Reason::ClientBlocked
                      && j[1].broker_id == "spokeo" && j[1].date == "2026-01-10",
                  "and every field survives the round trip");
            check(journal_validate(j).empty(), "what the pump wrote validates");

            {
                // The property the whole file format was chosen for.
                std::ifstream in(f);
                std::string l1, l2;
                std::getline(in, l1); std::getline(in, l2);
                check(!l1.empty() && !l2.empty()
                          && l1.find('\n') == std::string::npos,
                      "one entry per line -- an appended row, not a rewritten file");
            }
            {
                const auto mode = std::filesystem::status(f).permissions();
                check((mode & (std::filesystem::perms::group_all
                               | std::filesystem::perms::others_all))
                          == std::filesystem::perms::none,
                      "and the file is 0600 -- no group, no other");
            }

            std::printf("\na torn tail costs one line, never the file\n");
            {
                std::ofstream tear(f, std::ios::app);
                tear << "{\"seq\": 3, \"kind\": \"chec";   // killed mid-write
            }
            skipped = 0; err.clear();
            Journal torn = journal_load(f, &err, &skipped);
            check(torn.size() == 2 && skipped == 1 && err.empty(),
                  "the half-written line is skipped and the good ones survive");

            Case k3 = mkcase("a", "spokeo");
            Entry e3 = entry_declined(k3, Reason::NoTunnel, "2026-01-20");
            check(journal_record(f, e3) && e3.seq == 3,
                  "the next append still lands on top of the damage");
            skipped = 0;
            Journal healed = journal_load(f, &err, &skipped);
            check(healed.size() == 3 && skipped == 1,
                  "and it healed the tear into ONE bad line rather than fusing to it");
            check(healed[2].kind == Kind::Declined && healed[2].reason == Reason::NoTunnel,
                  "the entry written after the damage is intact");

            std::printf("\nan entry from a newer delr survives an older binary\n");
            {
                const std::string g = tmp_path("delr_journal_fwd.ndjson");
                std::filesystem::remove(g);
                {
                    std::ofstream fut(g);
                    fut << R"({"seq":1,"date":"2026-06-01","case_id":"a",)"
                           R"("broker_id":"spokeo","kind":"amended","outcome":"never",)"
                           R"("reason":"none","from":"unknown","to":"unknown",)"
                           R"("provenance":"none","other_id":""})" << "\n";
                }
                Journal fwd = journal_load(g);
                check(fwd.size() == 1 && fwd[0].kind == Kind::Other,
                      "a kind we have never heard of decodes as Other");
                check(fwd[0].kind_raw == "amended",
                      "with its label kept -- the row is not flattened");
                check(fwd[0].case_id == "a" && fwd[0].date == "2026-06-01",
                      "and everything we DO understand about it is still there");

                const std::string h = tmp_path("delr_journal_fwd2.ndjson");
                std::filesystem::remove(h);
                Entry pass = fwd[0];
                check(journal_append(h, pass, 1), "it can be written back out");
                Journal again = journal_load(h);
                check(again.size() == 1 && again[0].kind_raw == "amended",
                      "and comes back as 'amended', not as 'other' -- proof is not destroyed");
                std::filesystem::remove(g);
                std::filesystem::remove(h);

                // ── The direction s16 could only test by proxy ───────────────
                // That session pinned forward tolerance against a word it had
                // invented, which proves the mechanism and not the migration.
                // This is the real thing: a row an s16 binary would have
                // handed back as Other, read by the binary that now owns the
                // kind. It has to come back as the kind, not as the label.
                const std::string m = tmp_path("delr_journal_fwd3.ndjson");
                std::filesystem::remove(m);
                {
                    std::ofstream older(m);
                    older << R"({"seq":1,"date":"2026-06-01","case_id":"a",)"
                             R"("broker_id":"spokeo","kind":"filed","outcome":"never",)"
                             R"("reason":"none","from":"unknown","to":"unknown",)"
                             R"("provenance":"none","other_id":"","channel":"email"})"
                          << "\n";
                }
                Journal now = journal_load(m);
                check(now.size() == 1 && now[0].kind == Kind::Filed &&
                          now[0].kind_raw.empty(),
                      "and a kind this binary DOES know comes back as the kind, not the label");
                check(now[0].channel == Method::Email,
                      "with the channel it went out on");
                check(journal_validate(now).empty(),
                      "and validates -- the round trip through an older binary cost nothing");

                // The row as an s16 binary would have written it back: label
                // preserved, but nothing it could not parse. A `filed` with no
                // channel is exactly that, and validation is what notices.
                Journal lossy = now;
                lossy[0].channel = Method::Unknown;
                check(!journal_validate(lossy).empty(),
                      "a filing with no channel cannot anchor a follow-up, and is said so");
                std::filesystem::remove(m);
            }

            std::printf("\nthe append never refuses on content\n");
            {
                // Deliberately invalid: no case, no reason, backwards date. It
                // still lands. The moment an event happens is the worst
                // possible moment to decide it was not worth recording.
                Entry bad;
                bad.kind = Kind::Checked;
                bad.date = "1999-01-01";
                bad.outcome = Outcome::Indeterminate;
                check(journal_record(f, bad), "a malformed entry is still recorded");
                Journal with_bad = journal_load(f);
                check(!journal_validate(with_bad).empty(),
                      "and validation is what notices, AFTER it is safely on disk");
            }

            std::filesystem::remove(f);
        }

        std::printf("\nfiling -- an act the app records and does not perform\n");
        {
            Case k = mkcase("c9", "spokeo");
            const Entry f = entry_filed(k, Method::Email, "2026-03-01");
            check(f.kind == Kind::Filed && f.case_id == "c9" &&
                      f.broker_id == "spokeo" && f.date == "2026-03-01",
                  "the entry reads the case, like every other builder");
            check(f.channel == Method::Email, "and carries the channel it went out on");
            // A filing is not a look. Borrowing the check fields to describe
            // one would make the history claim we saw something we did not.
            check(f.outcome == Outcome::Never && f.reason == Reason::None,
                  "and no outcome and no reason -- nothing was fetched");
            check(std::string(log_ref(f)).find("spokeo") == std::string::npos,
                  "its log ref names the case, not the broker");

            Journal j;
            Entry a = f; a.seq = 1;
            j.push_back(a);
            check(journal_validate(j).empty(), "a filing validates");

            Entry no_channel = a; no_channel.channel = Method::Unknown;
            Journal bad; bad.push_back(no_channel);
            check(!journal_validate(bad).empty(), "one with no channel does not");
            Entry with_outcome = a; with_outcome.outcome = Outcome::Listed;
            Journal bad2; bad2.push_back(with_outcome);
            check(!journal_validate(bad2).empty(), "nor one carrying an outcome");

            // ── The anchor a deadline runs from ──────────────────────────────
            check(journal_filed_on(j, "c9") == "2026-03-01",
                  "the filing date is readable off the history");
            check(journal_filed_on(j, "c1").empty(),
                  "and a case that has never been filed for has no filing date");

            // A second request is a follow-up. The clock still runs from the
            // first one -- an app that moved the date every time the user
            // re-sent would hand a broker a fresh deadline for ignoring the
            // last one.
            Entry again = entry_filed(k, Method::Web, "2026-05-01");
            again.seq = 2;
            j.push_back(again);
            check(journal_filed_on(j, "c9") == "2026-03-01",
                  "and a follow-up does not move it");

            // The sentence the two tables produce together, and neither alone.
            Statute law;
            law.id = "us-tn-tipa"; law.jurisdiction = "US-TN";
            law.name = "Tennessee Information Protection Act";
            law.respond_days = 45; law.extension_days = 45;
            check(statute_due(law, journal_filed_on(j, "c9")) == "2026-04-15",
                  "a statutory deadline is the history's date and the statute's number");
        }

        std::printf("\napply_filed -- the caseload's own copy of it\n");
        {
            Case k = mkcase("c10", "spokeo");
            k.outcome = Outcome::Listed;
            check(k.status == Status::Found && k.requested.empty(),
                  "a found case has asked for nothing yet");

            Case filed = apply_filed(k, "2026-03-01");
            check(filed.status == Status::Requested && filed.requested == "2026-03-01",
                  "filing moves the standing and dates the request");
            // Different axis, untouched. Same discipline as `apply_check`
            // refusing to move `status`.
            check(filed.outcome == Outcome::Listed && filed.reason == Reason::None &&
                      filed.last_verified == k.last_verified &&
                      filed.next_check == k.next_check,
                  "and leaves what we SAW, and when we look next, exactly alone");

            Case twice = apply_filed(filed, "2026-05-01");
            check(twice.requested == "2026-03-01",
                  "a second filing does not restart the clock");

            for (Status s : {Status::Removed, Status::Relisted, Status::Abandoned}) {
                Case term = k; term.status = s;
                check(apply_filed(term, "2026-03-01").status == s,
                      std::string("a ") + status_name(s) +
                          " case comes back untouched rather than quietly reopened");
            }

            check(caseload_validate(Caseload{filed}).empty(),
                  "and the result of a filing is a valid case");
        }

        std::printf("\npaths\n");
        check(delr::paths::journal_file().find("journal.ndjson") != std::string::npos,
              "the journal lives under state with the caseload");
        check(delr::paths::journal_file() != delr::paths::cases_file()
                  && delr::paths::journal_file() != delr::paths::profile_file(),
              "and on top of nothing");
    }


    // ─────────────────────────────────────────────────────────────────────────
    // core/Statute -- the third asset class
    // ─────────────────────────────────────────────────────────────────────────
    std::printf("\nthe jurisdiction key\n");
    {
        check(jurisdiction_valid("US-CA") && jurisdiction_valid("US-TN"),
              "US-CA is a key");
        check(!jurisdiction_valid("CA"),
              "a bare CA is not -- California and Canada are both CA to a human");
        check(!jurisdiction_valid("us-ca") && !jurisdiction_valid("US-") &&
                  !jurisdiction_valid(""),
              "and neither is lowercase, a stub, or nothing");

        check(jurisdiction_normalize("tn") == "US-TN",
              "a bare two-letter state widens to US, in ONE place");
        check(jurisdiction_normalize("  us-ca  ") == "US-CA",
              "trimmed and uppercased");
        // The important half. An unrecognised residency has to land on "no
        // statute", which is safe, and never on the wrong one.
        check(jurisdiction_normalize("California").empty() &&
                  jurisdiction_normalize("Tennessee, USA").empty(),
              "and anything it cannot make sense of comes back empty, not guessed");
        check(jurisdiction_normalize("").empty(), "empty in, empty out");
        check(jurisdiction_region("US-TN") == "TN" && jurisdiction_region("TN").empty(),
              "the region is the part after the hyphen, or nothing");
    }

    std::printf("\nthe statute table\n");
    {
        Statutes t;
        Statute ca;
        ca.id = "us-ca-ccpa"; ca.jurisdiction = "US-CA";
        ca.name = "California Consumer Privacy Act"; ca.short_name = "CCPA";
        ca.citation = "Cal. Civ. Code s 1798.105";
        ca.respond_days = 45; ca.extension_days = 45;
        t.push_back(ca);

        Statute tn;
        tn.id = "us-tn-tipa"; tn.jurisdiction = "US-TN";
        tn.name = "Tennessee Information Protection Act"; tn.short_name = "TIPA";
        tn.respond_days = 45; tn.extension_days = 45;
        t.push_back(tn);

        check(statute_for(t, "US-CA") != nullptr, "a jurisdiction with a row finds it");
        // The answer the whole module is shaped around. Most places have no
        // deletion right and a null here is CORRECT, not a lookup failure.
        check(statute_for(t, "US-WY") == nullptr,
              "a jurisdiction without one gets null, which is a legitimate answer");
        check(statute_for(t, "") == nullptr,
              "and an empty residency matches nothing rather than the first row");
        check(statute_find(t, "us-tn-tipa") != nullptr,
              "and a filing can find the row it was filed under, by id");
        check(statute_find(t, "us-xx-none") == nullptr && statute_find(t, "") == nullptr,
              "by id, an unknown one is null too");

        check(statute_due(ca, "2026-03-01") == "2026-04-15",
              "the deadline is the filing date plus the statutory days");
        check(statute_due_extended(ca, "2026-03-01") == "2026-05-30",
              "and the extension is on top of it, not instead of it");

        Statute none;
        none.id = "x"; none.jurisdiction = "US-XX"; none.name = "None Act";
        check(statute_due(none, "2026-03-01").empty(),
              "a row that states no deadline produces no date -- never 'due today'");
        check(statute_due(ca, "not-a-date").empty(),
              "and an unusable filing date produces none either");

        check(statutes_validate(t).empty(), "a clean table has nothing to say");

        Statutes dupe = t;
        Statute second_ca = ca; second_ca.id = "us-ca-other";
        dupe.push_back(second_ca);
        // The one duplicate that is not tidiness. Two rows for one place makes
        // "which law am I invoking" depend on file order.
        check(!statutes_validate(dupe).empty(),
              "two statutes for one jurisdiction is refused, not resolved by order");

        Statutes badid = t; badid.push_back(ca);
        check(!statutes_validate(badid).empty(), "a duplicate id is refused");

        Statutes shape = t; shape[0].jurisdiction = "USCA";
        check(!statutes_validate(shape).empty(), "a malformed jurisdiction is refused");

        Statutes nameless = t; nameless[1].name.clear();
        check(!statutes_validate(nameless).empty(),
              "and a row that cannot be named cannot be cited");

        Statutes neg = t; neg[0].respond_days = -1;
        check(!statutes_validate(neg).empty(), "negative days are refused");

        Statute given = ca;
        given.provided_only = true;
        check(!statute_provided_only(ca, "2026-12-31") &&
                  statute_provided_only(given, "2026-12-31"),
              "a right limited to provided data says so");
        given.provided_only_until = "2027-01-01";
        check(statute_provided_only(given, "2026-12-31") &&
                  !statute_provided_only(given, "2027-01-01"),
              "until the day the limit ends, and not on it");
        check(statute_provided_only(given, "not-a-date"),
              "and not knowing the date claims less, not more");
        check(statutes_validate({given}).empty(), "a dated limit is a clean row");
        Statute stray = ca; stray.provided_only_until = "2027-01-01";
        Statute undated = given; undated.provided_only_until = "soon";
        check(!statutes_validate({stray}).empty() && !statutes_validate({undated}).empty(),
              "an end date with no limit, or that is no date, is refused");
        t[0].provided_only = true; t[0].provided_only_until = "2027-01-01";

        const std::string f = tmp_path("delr_selftest_statutes.json");
        std::filesystem::remove(f);
        check(statutes_load(f).empty(),
              "a missing table is empty, not an error -- every request composes as a courtesy");
        check(statutes_save(f, t), "the table writes");
        Statutes back = statutes_load(f);
        check(back.size() == 2 && back[0].citation == ca.citation &&
                  back[1].short_name == "TIPA" && back[0].extension_days == 45 &&
                  back[0].provided_only && back[0].provided_only_until == "2027-01-01" &&
                  !back[1].provided_only &&
                  back[1].requires_residency_statement,
              "and round-trips -- what you save is what you load");
        std::filesystem::remove(f);
    }

    // ─────────────────────────────────────────────────────────────────────────
    // core/Compose -- the request, composed and never sent
    // ─────────────────────────────────────────────────────────────────────────
    std::printf("\nwhich channel a request would really use\n");
    {
        Broker e = mk("emailer", Method::Email);
        Broker w = mk("former",  Method::Web);
        check(compose_channel(e) == Method::Email && compose_channel(w) == Method::Web,
              "a declared method with an address behind it is the channel");

        Broker hollow = mk("hollow", Method::Email);
        hollow.opt_out_email.clear();
        check(compose_channel(hollow) == Method::Unknown,
              "a declared method with NOTHING behind it is not a channel, whatever the column says");

        Broker fallback = mk("fallback", Method::Unknown);
        fallback.opt_out_email = "privacy@fallback.example";
        check(compose_channel(fallback) == Method::Email,
              "an address that exists beats a method that was never declared");

        Broker drop = mk("dropper", Method::Drop);
        check(compose_channel(drop) == Method::Drop,
              "a drop-only broker with no address of its own has only the platform");
        drop.opt_out_email = "privacy@dropper.example";
        check(compose_channel(drop) == Method::Email,
              "and gains a direct route the moment the roster holds one");

        check(compose_channel(mk("caller", Method::Phone)) == Method::Phone &&
                  compose_channel(mk("posty", Method::Postal)) == Method::Postal,
              "phone and postal are reported as themselves rather than papered over");
    }

    std::printf("\nthe request\n");
    {
        Profile p;
        p.full_name = "Jane Q Public";
        p.emails = {"jane@example.org", "old@example.net"};
        p.contact_email = "jane@example.org";
        p.residency = "US-TN";
        p.also_known_as = {"Jane Public", "J. Q. Public"};
        p.places = {"Nashville, TN"};
        p.phones = {"(615) 555-0100"};
        p.note = "do not send this anywhere";

        Statute law;
        law.id = "us-tn-tipa"; law.jurisdiction = "US-TN";
        law.name = "Tennessee Information Protection Act"; law.short_name = "TIPA";
        law.respond_days = 45; law.extension_days = 45;

        Broker b = mk("spokeo", Method::Email);
        Case k = mkcase("spokeo-1", "spokeo");
        k.outcome = Outcome::Listed;   // we have actually seen it
        k.note = "found via a friend";

        Request r = compose_request(p, b, k, &law, "2026-03-01");

        check(r.sendable, "a whole profile, a real channel and a seen listing composes");
        check(r.channel == Method::Email && r.to == "privacy@spokeo.example",
              "addressed to the broker's own opt-out inbox");
        check(r.body.find(k.url) != std::string::npos,
              "the listing url is in it -- it is the only unambiguous handle on the record");
        check(r.body.find("Jane Q Public") != std::string::npos,
              "so is the name printed on that record");
        check(r.body.find("jane@example.org") != std::string::npos,
              "and an address for them to answer");
        check(r.statute_id == "us-tn-tipa" && r.respond_days == 45,
              "the request knows which row it stands on");
        check(r.body.find("Tennessee Information Protection Act") != std::string::npos &&
                  r.body.find("45 days") != std::string::npos,
              "which it names, with the deadline that runs from it");
        check(r.body.find("resident of TN") != std::string::npos,
              "and asserts the residency that triggers the duty");

        // ── Minimum viable disclosure, which is the whole design ─────────────
        check(r.body.find("Jane Public") == std::string::npos &&
                  r.body.find("Nashville") == std::string::npos &&
                  r.body.find("555-0100") == std::string::npos &&
                  r.body.find("old@example.net") == std::string::npos,
              "and carries NONE of the rest of the profile by default");
        check(!request_has(r, Caution::DisclosesExtra),
              "a default request discloses nothing beyond the broker's own page");

        // Free text never travels. Both notes are marked PII-adjacent, and
        // free text is where a person writes what they would not have chosen
        // to send.
        check(r.body.find("do not send this anywhere") == std::string::npos &&
                  r.body.find("found via a friend") == std::string::npos,
              "neither note appears in the request. Ever.");

        ComposeOptions opt;
        opt.include_aliases = true;
        opt.include_places  = true;
        opt.include_phones  = true;
        opt.include_emails  = true;
        Request more = compose_request(p, b, k, &law, "2026-03-01", opt);
        check(more.body.find("Jane Public") != std::string::npos &&
                  more.body.find("Nashville, TN") != std::string::npos &&
                  more.body.find("(615) 555-0100") != std::string::npos,
              "turned on, each extra fact appears");
        check(more.body.find("old@example.net") != std::string::npos,
              "including the other addresses");
        check(more.body.find("Please reply to jane@example.org") != std::string::npos,
              "and the reply address is still asked for");
        // Counted once, not twice: the address they are told to reply to is
        // not also listed as an alternative.
        check(more.body.find("    - jane@example.org") == std::string::npos,
              "but the reply address is not ALSO listed as an extra");
        check(request_has(more, Caution::DisclosesExtra),
              "and the trade is stated rather than assumed");
    }

    std::printf("\nno row, no claim\n");
    {
        Profile p;
        p.full_name = "Jane Q Public";
        p.emails = {"jane@example.org"};
        p.contact_email = "jane@example.org";
        Broker b = mk("spokeo", Method::Email);
        Case k = mkcase("spokeo-1", "spokeo");
        k.outcome = Outcome::Listed;

        // No residency and no law: the commonest state in the country.
        Request r = compose_request(p, b, k, nullptr, "2026-03-01");
        check(r.sendable, "a courtesy request still goes -- most brokers honour one");
        check(r.statute_id.empty() && r.respond_days == 0,
              "standing on no law, and saying so in the fields");
        check(r.body.find("published privacy policy") != std::string::npos,
              "the text asks under their own policy instead");
        check(r.body.find("requires a response within") == std::string::npos,
              "and claims NO deadline -- a bluff is checkable in thirty seconds");
        check(r.body.find("resident of") == std::string::npos,
              "nor states a residency it was never told");
        check(request_has(r, Caution::NoStatute) && request_has(r, Caution::NoResidency),
              "both are said out loud to the user");

        Statute bare;
        bare.id = "us-tn-tipa"; bare.jurisdiction = "US-TN";
        bare.name = "Tennessee Information Protection Act";
        bare.short_name = "TIPA"; bare.respond_days = 45;
        p.residency = "US-TN";
        Request named = compose_request(p, b, k, &bare, "2026-03-01");
        check(named.body.find("Tennessee Information Protection Act") != std::string::npos,
              "an unverified row still names the act");
        // The fail-closed rule, one level down at the field. Compared against
        // the same row WITH a citation, so the check is about the field and
        // not about some other bracket happening to be absent.
        Statute cited = bare;
        cited.citation = "Tenn. Code s 47-18-0000";
        Request with_cite = compose_request(p, b, k, &cited, "2026-03-01");
        check(with_cite.body.find("Tenn. Code s 47-18-0000") != std::string::npos,
              "a verified row DOES print its section number");
        check(named.body.find("Tenn. Code") == std::string::npos &&
                  named.body.find("(") == std::string::npos,
              "and an unverified one cites nothing, because inventing one would be a bluff");
        check(request_has(named, Caution::NoCitation),
              "which the user is told, rather than left to notice");

        // An act that reaches only what the user handed over, sent to a company
        // that got it from somebody else.
        Statute given = cited;
        given.provided_only = true; given.provided_only_until = "2027-01-01";
        Request part = compose_request(p, b, k, &given, "2026-12-31");
        check(part.sendable && request_has(part, Caution::ProvidedDataOnly) &&
                  part.body.find("obtained from someone other than me") != std::string::npos,
              "a limited right is claimed for its part, and the rest is asked for");
        Request whole = compose_request(p, b, k, &given, "2027-01-01");
        check(!request_has(whole, Caution::ProvidedDataOnly) &&
                  whole.body.find("someone other than me") == std::string::npos,
              "and once the limit ends the whole request stands on the act");
    }

    std::printf("\nwhat the user has to know before they press send\n");
    {
        Profile p;
        p.full_name = "Jane Q Public";
        p.emails = {"jane@example.org"};
        p.contact_email = "jane@example.org";
        Case k = mkcase("x-1", "x");
        k.outcome = Outcome::Listed;

        Broker none = mk("nowhere", Method::Postal);
        Request r = compose_request(p, none, k, nullptr, "2026-03-01");
        check(!r.sendable && request_has(r, Caution::NoChannel),
              "no address of any kind: nothing can go out");
        check(!r.body.empty(),
              "the text is composed anyway -- a user may still want to see what it WOULD say");

        Broker phone = mk("callme", Method::Phone);
        check(request_has(compose_request(p, phone, k, nullptr, "2026-03-01"),
                          Caution::ChannelNotComposable),
              "a telephone opt-out is not a letter and is not pretended into one");

        Broker shut = mk("shut", Method::Unknown);
        shut.closed = true;
        Request late = compose_request(p, shut, k, nullptr, "2026-03-01");
        check(!late.sendable && request_has(late, Caution::BrokerClosed) &&
                  !request_has(late, Caution::NoChannel),
              "a company that shut down is not a missing address, and nothing goes out");

        Profile nameless = p; nameless.full_name.clear();
        Request anon = compose_request(nameless, mk("spokeo", Method::Email), k,
                                       nullptr, "2026-03-01");
        check(!anon.sendable && request_has(anon, Caution::NoName),
              "a request that cannot say whose record it is about does not go");

        Profile noreply = p; noreply.contact_email.clear();
        Request nr = compose_request(noreply, mk("spokeo", Method::Email), k,
                                     nullptr, "2026-03-01");
        check(request_has(nr, Caution::NoContactEmail) && nr.sendable,
              "no reply address weakens the request without blocking it");
        check(nr.body.find("Please reply to") == std::string::npos,
              "and the letter does not ask them to reply to nowhere");

        Broker id = mk("idcheck", Method::Email); id.requires_id = true;
        check(request_has(compose_request(p, id, k, nullptr, "2026-03-01"),
                          Caution::RequiresId),
              "a photo-ID demand is surfaced before sending, not after");

        Broker fcra = mk("bureau", Method::Email); fcra.fcra_regulated = true;
        check(request_has(compose_request(p, fcra, k, nullptr, "2026-03-01"),
                          Caution::FcraRegulated),
              "an FCRA broker may lawfully refuse, and a refusal is a correct outcome");

        Broker web = mk("formy", Method::Web);
        Request wr = compose_request(p, web, k, nullptr, "2026-03-01");
        check(wr.sendable && wr.channel == Method::Web &&
                  wr.to == "https://formy.example/optout" &&
                  request_has(wr, Caution::WebFormOnly),
              "a web form is a channel, and the text is what to paste into it");

        // The platform, and which side of it the user is on. Opposite
        // instructions, so two values rather than one.
        Broker drop = mk("dropper", Method::Drop);
        drop.opt_out_email = "privacy@dropper.example";
        Profile ca = p; ca.residency = "US-CA";
        check(request_has(compose_request(ca, drop, k, nullptr, "2026-03-01"),
                          Caution::DropCovered),
              "a CA resident is told the platform reaches every broker at once");
        Profile tn = p; tn.residency = "US-TN";
        check(request_has(compose_request(tn, drop, k, nullptr, "2026-03-01"),
                          Caution::DropNotYours),
              "and a TN resident is told it will not help them");

        // The sharpest one: filing against a listing we never saw hands a
        // broker a name they may not have had.
        Case unseen = mkcase("x-2", "x");
        check(unseen.outcome == Outcome::Never, "a fresh case has never been checked");
        check(request_has(compose_request(p, mk("spokeo", Method::Email), unseen,
                                          nullptr, "2026-03-01"),
                          Caution::UnverifiedListing),
              "and filing against it is flagged: a disclosure with no confirmed target");
        Case walled = mkcase("x-3", "x");
        walled.outcome = Outcome::Indeterminate; walled.reason = Reason::EgressBlocked;
        check(request_has(compose_request(p, mk("spokeo", Method::Email), walled,
                                          nullptr, "2026-03-01"),
                          Caution::UnverifiedListing),
              "as is one we tried to see and were walled off from");

        // Ordering is a contract: "there is nowhere to send this" must not sit
        // under "they might ask for ID".
        Broker bad = mk("nowhere2", Method::Postal);
        bad.requires_id = true; bad.fcra_regulated = true;
        Request messy = compose_request(nameless, bad, unseen, nullptr, "2026-03-01");
        check(messy.cautions.size() >= 3 && caution_blocking(messy.cautions.front()),
              "blocking cautions sort to the front");
        check(!caution_blocking(messy.cautions.back()),
              "and the rest follow");

        // Every value carries words, and they are the core's words rather than
        // a window's -- two surfaces cannot describe one caution differently.
        for (Caution c : {Caution::NoName, Caution::NoChannel,
                          Caution::ChannelNotComposable, Caution::NoContactEmail,
                          Caution::NoResidency, Caution::NoStatute,
                          Caution::NoCitation, Caution::ProvidedDataOnly,
                          Caution::BrokerClosed, Caution::WebFormOnly,
                          Caution::RequiresId, Caution::FcraRegulated,
                          Caution::DropCovered, Caution::DropNotYours,
                          Caution::DisclosesExtra, Caution::UnverifiedListing}) {
            if (std::string(caution_text(c)).empty() ||
                std::string(caution_name(c)) == "unknown") {
                check(false, std::string("caution ") + caution_name(c) + " has words");
            }
        }
        check(true, "every caution has a name and a sentence");

        check(compose_log_ref(r).find("http") == std::string::npos &&
                  compose_log_ref(r).find("Jane") == std::string::npos &&
                  compose_log_ref(r).find("example") == std::string::npos,
              "and the log ref carries no name, no address and no url");
    }

    // ─────────────────────────────────────────────────────────────────────────
    // core/Teach -- authoring a rule by reading a page
    //
    // The two sample pages below are the whole argument of the module in
    // miniature: the same site chrome on both, a listing on one, a "no results"
    // on the other, and the user's own name sitting on the listing page waiting
    // to be clicked by mistake.
    // ─────────────────────────────────────────────────────────────────────────
    const std::string kListingPage =
        "<html><head><title>Example People Search</title>"
        "<style>.hidden{display:none}</style>"
        "<script>var x = 'no results found';</script></head>"
        "<body><nav>Example People Search</nav>"
        "<h1>Background Report for John Smith</h1>"
        "<p>John&nbsp;Smith, 52, Centerville TN</p>"
        "<a href='/r/1'>View Full Report</a>"
        "<p>This report may contain addresses, relatives, phone numbers and "
        "other public records gathered from a variety of sources, and is "
        "provided for informational purposes only.</p>"
        "<footer>Example People Search &mdash; all rights reserved</footer>"
        "</body></html>";

    const std::string kGonePage =
        "<html><head><title>Example People Search</title></head>"
        "<body><nav>Example People Search</nav>"
        "<h1>No results found.</h1>"
        "<p>We could not find anyone matching that name.</p>"
        "<footer>Example People Search &mdash; all rights reserved</footer>"
        "</body></html>";

    auto mkdraft = [&](bool with_listing, bool with_gone) {
        TeachDraft d;
        d.broker_id = "example-web";
        d.needles.terms = {"john smith", "centerville"};
        if (with_listing) teach_set_sample(d, Sample::Listing, kListingPage);
        if (with_gone)    teach_set_sample(d, Sample::Gone, kGonePage);
        return d;
    };

    std::printf("\nthe page, cut where a reader would cut it\n");
    {
        const auto segs = page_segments(kGonePage);
        auto has = [&](const std::string& s) {
            return std::find(segs.begin(), segs.end(), s) != segs.end();
        };
        check(has("no results found.") && has("we could not find anyone matching that name."),
              "markup says where the phrases are, so the segmenter cuts there");
        check(!has("no results found. we could not find anyone matching that name."),
              "and does not run two elements together");

        // The wall that blocks libcurl is the wall a person pastes around by
        // hand, and what they paste is browser TEXT with no tags in it at all.
        const auto plain = page_segments("No results found.\nWe could not find "
                                         "anyone matching that name.\n");
        check(plain.size() == 2 && plain[0] == "no results found.",
              "a page pasted as plain text cuts at its newlines instead");

        const auto listing = page_segments(kListingPage);
        auto contains_any = [&](const std::string& sub) {
            for (const std::string& s : listing)
                if (s.find(sub) != std::string::npos) return true;
            return false;
        };
        check(!contains_any("var x"),
              "script bodies never become candidate markers");
        check(contains_any("view full report"), "but the page's own copy does");

        // The long paragraph on the listing page is over the default cap.
        check(!contains_any("informational purposes only") &&
                  page_segments(kListingPage, 0).size() > listing.size(),
              "runs too long to be a marker are dropped, not truncated");

        check(page_text(kGonePage).find("no results found.") != std::string::npos,
              "and every segment still matches the page it came from");
    }

    std::printf("\nthe phrase that carries you along with it\n");
    {
        TeachDraft d = mkdraft(true, true);

        // The natural thing to click, and the thing that would put a name in a
        // file built to be shared.
        const MarkerProblem p = teach_add(d, Bucket::Present, "John Smith, 52, Centerville TN");
        check(p == MarkerProblem::CarriesNeedle, "a phrase with your own details in it is refused");
        check(marker_problem_blocking(p), "and the refusal blocks rather than warns");
        check(d.present.empty(), "so nothing was added");

        check(teach_add(d, Bucket::Present, "Background Report for") == MarkerProblem::None,
              "the same line minus the name is a perfectly good marker");

        // The needle test is against the MARKER, not against the page.
        check(d.present.size() == 1 && d.present[0] == "background report for",
              "and it is stored normalised, so the file says what the matcher runs");
    }

    std::printf("\nwhat the second page is for\n");
    {
        TeachDraft d = mkdraft(true, true);

        check(teach_add(d, Bucket::Present, "Example People Search") ==
                  MarkerProblem::OnBothPages,
              "a presence marker that is also on the empty page is site chrome");
        check(d.present.empty(), "and is refused rather than quietly weakening the rule");

        check(teach_add(d, Bucket::Fingerprint, "Example People Search") ==
                  MarkerProblem::None,
              "the same phrase is exactly what the fingerprint wants");

        check(teach_add(d, Bucket::Fingerprint, "View Full Report") ==
                  MarkerProblem::OnlyOnOnePage,
              "chrome missing from one of the two pages is not chrome");
        check(!marker_problem_blocking(MarkerProblem::OnlyOnOnePage) &&
                  d.fingerprint.size() == 2,
              "though that one is a warning -- it may still be what the author meant");

        check(teach_add(d, Bucket::Absent, "We could not find anyone matching") ==
                  MarkerProblem::None,
              "an absence marker read off the page that says so");
        check(teach_add(d, Bucket::Present, "we could not find anyone matching") ==
                  MarkerProblem::InOtherBucket,
              "and it cannot then also mean the opposite");

        check(teach_add(d, Bucket::Absent, "We could not find anyone matching") ==
                  MarkerProblem::AlreadyListed,
              "nor be listed twice");
        check(teach_add(d, Bucket::Present, "moon landing photographs") ==
                  MarkerProblem::NotOnThisPage,
              "nor be a phrase nobody has ever seen match");
        check(teach_add(d, Bucket::Present, "the") == MarkerProblem::TooShort,
              "nor be short enough to match every page ever written");
    }

    std::printf("\none page, and what it cannot tell you\n");
    {
        TeachDraft d = mkdraft(true, false);
        check(teach_add(d, Bucket::Absent, "No results found.") ==
                  MarkerProblem::Untestable,
              "with no empty page captured, an absence marker cannot be checked");
        check(d.absent.size() == 1,
              "it is still added -- a warning, because refusing would refuse the "
              "whole broker");

        check(teach_add(d, Bucket::Fingerprint, "Example People Search") ==
                  MarkerProblem::None,
              "a fingerprint is judged against every page there is, so one is enough");
    }

    std::printf("\nthe module proposing markers rather than only judging them\n");
    {
        TeachDraft d = mkdraft(true, true);
        const auto sug = teach_suggestions(d);
        auto find = [&](const std::string& t) -> const Suggestion* {
            for (const Suggestion& s : sug) if (s.text == t) return &s;
            return nullptr;
        };

        const Suggestion* gone = find("no results found.");
        const Suggestion* here = find("view full report");
        const Suggestion* both = find("example people search");
        check(gone && gone->suggests == Bucket::Absent,
              "a phrase only on the empty page is an absence marker");
        check(here && here->suggests == Bucket::Present,
              "a phrase only on the listing is a presence marker");
        check(both && both->suggests == Bucket::Fingerprint,
              "a phrase on both is the fingerprint -- the whole classification, "
              "and it needs both pages to exist");

        check(!sug.empty() && sug.front().suggests == Bucket::Absent,
              "absence leads the list: it is the half nobody can see from their "
              "own listing");

        for (const Suggestion& s : sug)
            if (s.text.find("john smith") != std::string::npos ||
                s.text.find("centerville") != std::string::npos)
                check(false, "a suggestion carried a needle");
        check(true, "and no suggestion carries the user's own terms at all");

        // Not offered-and-refused: never put on screen. A suggestion list is a
        // thing people screenshot.
        TeachDraft taught = mkdraft(true, true);
        teach_add(taught, Bucket::Absent, "No results found.");
        const auto after = teach_suggestions(taught);
        check(!std::any_of(after.begin(), after.end(),
                           [](const Suggestion& s) { return s.text == "no results found."; }),
              "and a marker already taken stops being suggested");
    }

    std::printf("\nthe rule, run while it is being written\n");
    {
        TeachDraft d;
        check(teach_preview(d).readiness == Readiness::NoBroker,
              "no broker: nothing to file a rule under");
        d.broker_id = "example-web";
        check(teach_preview(d).readiness == Readiness::NoSample,
              "no page: nothing to judge");

        d = mkdraft(true, true);
        check(teach_preview(d).readiness == Readiness::NoFingerprint,
              "no fingerprint: a login wall would read as a listing");
        teach_add(d, Bucket::Fingerprint, "Example People Search");
        check(teach_preview(d).readiness == Readiness::NoPresent,
              "then the half that says the record is there");
        teach_add(d, Bucket::Present, "View Full Report");
        check(teach_preview(d).readiness == Readiness::NoAbsent,
              "then the half that decides a listing has come down");

        teach_add(d, Bucket::Absent, "No results found.");
        const TeachPreview ok = teach_preview(d);
        check(ok.readiness == Readiness::Ready, "and then the rule works");
        check(ok.ran_listing && ok.listing == PageVerdict::Present &&
                  ok.ran_gone && ok.gone == PageVerdict::Absent,
              "proven by running the real page_check over both captured pages, "
              "not by counting markers");
        check(readiness_savable(Readiness::Ready) && ok.problems.empty(),
              "savable, with nothing the validator objects to");

        // The failure the preview exists to make visible: a marker that looked
        // reasonable and does not actually make the page read correctly.
        TeachDraft bad = mkdraft(true, true);
        teach_add(bad, Bucket::Fingerprint, "Example People Search");
        teach_add(bad, Bucket::Absent, "No results found.");
        bad.present.push_back("criminal records check");   // never judged; forced in
        const TeachPreview wrong = teach_preview(bad);
        check(wrong.readiness == Readiness::ListingWrong &&
                  wrong.listing == PageVerdict::Silent,
              "a marker that does not match leaves the listing page unreadable, "
              "and the preview says so before the rule ships");
        check(!readiness_savable(Readiness::ListingWrong),
              "and that cannot be saved");

        TeachDraft half = mkdraft(true, false);
        teach_add(half, Bucket::Fingerprint, "Example People Search");
        teach_add(half, Bucket::Present, "View Full Report");
        teach_add(half, Bucket::Absent, "No results found.");
        const TeachPreview one = teach_preview(half);
        check(one.readiness == Readiness::UntestedGone && one.ran_listing &&
                  !one.ran_gone,
              "one page gives a weaker answer that says it is weaker");
        check(readiness_savable(Readiness::UntestedGone),
              "savable anyway -- half a rule that admits it beats no rule");
    }

    std::printf("\nwhat comes out, and what does not\n");
    {
        TeachDraft d = mkdraft(true, true);
        teach_add(d, Bucket::Fingerprint, "Example People Search");
        teach_add(d, Bucket::Present, "Background Report for");
        teach_add(d, Bucket::Absent, "No results found.");
        d.needs_needle = true;
        d.notes = "Taught from a live page.";

        const PageRule p = teach_rule(d, "2026-08-23");
        check(p.reviewed == "2026-08-23",
              "the review date is EARNED: the author just read the live page");
        check(p.broker_id == "example-web" && p.needs_needle && !p.funnel_only,
              "and the rule carries what the draft was for");
        check(rules_validate({p}).empty(), "a taught rule passes the file's own gate");

        // The samples and the needles do not travel. This is the property the
        // whole module is arranged around, so it is checked rather than assumed.
        std::string all;
        for (const auto* l : {&p.fingerprint, &p.present, &p.absent})
            for (const std::string& m : *l) all += m + " ";
        all += p.notes + " " + p.reviewed + " " + p.broker_id;
        check(all.find("john smith") == std::string::npos &&
                  all.find("centerville") == std::string::npos &&
                  all.find("52") == std::string::npos,
              "and carries no needle, no page and nothing about the person");

        const TeachDraft again = teach_from_rule(p);
        check(again.present == d.present && again.absent == d.absent &&
                  again.needs_needle && again.listing.text.empty(),
              "re-teaching a rotted rule starts from what is there, with no "
              "samples inherited");

        const std::string ref = teach_log_ref(d);
        check(ref.find("john smith") == std::string::npos &&
                  ref.find("background report") == std::string::npos &&
                  ref.find("example people search") == std::string::npos,
              "and the log ref carries counts, never a marker and never a needle");

        for (MarkerProblem m : {MarkerProblem::None, MarkerProblem::Blank,
                                MarkerProblem::TooShort, MarkerProblem::CarriesNeedle,
                                MarkerProblem::NotOnThisPage, MarkerProblem::AlreadyListed,
                                MarkerProblem::InOtherBucket, MarkerProblem::OnBothPages,
                                MarkerProblem::TooLong, MarkerProblem::OnlyOnOnePage,
                                MarkerProblem::Untestable}) {
            if (std::string(marker_problem_text(m)).empty() ||
                std::string(marker_problem_name(m)) == "unknown")
                check(false, std::string("marker problem ") + marker_problem_name(m) +
                                 " has words");
        }
        for (Readiness r : {Readiness::NoBroker, Readiness::NoSample,
                            Readiness::NoFingerprint, Readiness::NoPresent,
                            Readiness::NoAbsent, Readiness::ListingWrong,
                            Readiness::GoneWrong, Readiness::Invalid,
                            Readiness::UntestedGone, Readiness::Ready}) {
            if (std::string(readiness_text(r)).empty() ||
                std::string(readiness_name(r)) == "unknown")
                check(false, std::string("readiness ") + readiness_name(r) + " has words");
        }
        for (Bucket b : {Bucket::Fingerprint, Bucket::Present, Bucket::Absent}) {
            if (std::string(bucket_text(b)).empty() ||
                std::string(bucket_name(b)) == "unknown")
                check(false, std::string("bucket ") + bucket_name(b) + " has words");
        }
        check(true, "every problem, readiness and bucket has a name and a sentence");
    }

    std::printf("\ntwo rules files, one table\n");
    {
        PageRules shipped;
        PageRule a; a.broker_id = "alpha"; a.fingerprint = {"alpha co"};
        a.present = {"record on file"}; a.absent = {"no matching record"};
        a.notes = "shipped";
        PageRule b; b.broker_id = "beta"; b.fingerprint = {"beta co"};
        b.present = {"report ready"}; b.absent = {"nothing found here"};
        shipped = {a, b};

        PageRule mine = a;
        mine.notes = "taught";
        mine.absent = {"no matching record", "this record has been deleted"};

        const PageRules merged = rules_merge(shipped, {mine});
        check(merged.size() == 2, "an authored rule replaces rather than joins");
        const PageRule* got = rules_find(merged, "alpha");
        check(got && got->notes == "taught" && got->absent.size() == 2,
              "and wins -- the shipped rule that rotted is what somebody sat "
              "down to re-teach");
        check(rules_find(merged, "beta") != nullptr,
              "brokers nobody has taught keep the rule that shipped");

        PageRule fresh; fresh.broker_id = "gamma"; fresh.fingerprint = {"gamma co"};
        fresh.present = {"profile found"}; fresh.absent = {"no such person"};
        PageRules grown = merged;
        rules_upsert(grown, fresh);
        check(grown.size() == 3 && rules_find(grown, "gamma"),
              "a rule for a broker with none appends");

        PageRule anon; anon.broker_id = "";
        rules_upsert(grown, anon);
        check(grown.size() == 3, "and a rule nothing can find is not a rule");

        check(rules_validate(merged).empty(),
              "the merged table is the one that has to validate, and does");

        // The pump both files share.
        const std::string f = tmp_path("delr_rules_local.json");
        check(rules_save(f, {mine}) && rules_load(f).size() == 1 &&
                  rules_load(f)[0].absent.size() == 2,
              "and the authored file round-trips through the same pump as the "
              "shipped one");
        std::filesystem::remove(f);
    }

    std::printf("\nthe arc: an unreadable broker, taught, and then read\n");
    {
        // The whole point of the session in one check. Before: a broker with
        // no rule is fetchable and unreadable, and the caseload says so rather
        // than guessing. After: the same bytes produce a removal.
        Caseload load = {mkcase("c-1", "example-web")};
        check(page_check(nullptr, 200, kGonePage) == PageVerdict::NoRule &&
                  page_outcome(PageVerdict::NoRule).outcome == Outcome::Indeterminate,
              "with no rule, the broker's own “no results” page tells us nothing");

        TeachDraft d = mkdraft(true, true);
        teach_add(d, Bucket::Fingerprint, "Example People Search");
        teach_add(d, Bucket::Present, "View Full Report");
        teach_add(d, Bucket::Absent, "No results found.");
        const PageRule taught = teach_rule(d, "2026-08-23");

        // Through the pump and the merge, as the Shell does it -- not from the
        // struct in hand. A rule that only works before it has been written to
        // a file and read back is a rule that works in a test.
        const std::string local = tmp_path("delr_arc_local.json");
        check(rules_save(local, {taught}), "the authored rule writes");
        const PageRules merged = rules_merge({}, rules_load(local));
        const PageRule* live = rules_find(merged, "example-web");
        check(live != nullptr, "and comes back out of the merged table");

        const PageVerdict v = page_check(live, 200, kGonePage);
        check(v == PageVerdict::Absent &&
                  page_outcome(v).outcome == Outcome::NotFound,
              "and now the same bytes read as a removal");

        // Fail-closed still governs everything around it. Teaching a rule does
        // not teach the app to believe a wall.
        check(page_check(live, 403, kGonePage) != PageVerdict::Absent &&
                  page_outcome(page_check(live, 403, kGonePage)).outcome ==
                      Outcome::Indeterminate,
              "while a wall serving the same body is still no evidence at all");

        const Case after = apply_page_verdict(load[0], v, "2026-08-23", 45);
        check(after.outcome == Outcome::NotFound &&
                  after.status == load[0].status,
              "the caseload records what was seen and still leaves believing "
              "it to promotion_for");
        std::filesystem::remove(local);
    }

    std::printf("\nwhere an authored rule lives\n");
    {
        const std::string keep_state = std::getenv("DELR_STATE") ? std::getenv("DELR_STATE") : "";
        setenv("DELR_STATE", "/tmp/delr_teach_state", 1);
        unsetenv("DELR_RULES_LOCAL");
        check(delr::paths::rules_local_file() == "/tmp/delr_teach_state/rules.local.json",
              "an authored rule lands under state, which is the writable place "
              "that is not the source tree");
        check(delr::paths::rules_local_file() != delr::paths::rules_file(),
              "and never on top of the asset that ships in git");
        setenv("DELR_RULES_LOCAL", "/tmp/elsewhere.json", 1);
        check(delr::paths::rules_local_file() == "/tmp/elsewhere.json",
              "with the same per-file override every other path has");
        unsetenv("DELR_RULES_LOCAL");
        if (keep_state.empty()) unsetenv("DELR_STATE");
        else setenv("DELR_STATE", keep_state.c_str(), 1);
    }


    // ── core/Chase -- where a request stands, worked out rather than stored ──
    std::printf("\n\ncore/Chase -- the follow-up nobody was doing\n");
    {
        // A statute with real numbers, so the arithmetic has something to bite
        // on. Shaped like California's: 45 days, 45 more if they say so.
        Statute law;
        law.id = "us-xx-test";
        law.jurisdiction = "US-XX";
        law.name = "Test Deletion Act";
        law.respond_days = 45;
        law.extension_days = 45;

        const std::string today = "2026-08-23";

        // A filing, journalled. `filed` is 2026-06-01, so the plain deadline is
        // 2026-07-16 -- past -- and the extended one is 2026-08-30, which is not.
        const auto filed_case = [](const std::string& id) {
            Case k = mkcase(id, "acme");
            k.status = Status::Requested;
            k.requested = "2026-06-01";
            return k;
        };
        const auto row = [](const Case& k, Kind kind, const std::string& date) {
            Entry e;
            e.seq = 0;
            e.date = date;
            e.case_id = k.id;
            e.broker_id = k.broker_id;
            e.kind = kind;
            return e;
        };

        std::printf("\nthe enum round-trips, because it will be on disk forever\n");
        {
            const Answer answers[] = {Answer::None, Answer::Acknowledged,
                                      Answer::Extended, Answer::Verification,
                                      Answer::Confirmed, Answer::Refused};
            bool ok = true;
            for (Answer a : answers) if (answer_from(answer_name(a)) != a) ok = false;
            check(ok, "every Answer survives a name/from round trip");

            const Refusal grounds[] = {Refusal::None, Refusal::Exempt,
                                       Refusal::NoRecord, Refusal::Unverified,
                                       Refusal::Denied};
            ok = true;
            for (Refusal r : grounds) if (refusal_from(refusal_name(r)) != r) ok = false;
            check(ok, "and every Refusal ground with it");

            check(status_from(status_name(Status::Refused)) == Status::Refused,
                  "Status::Refused round-trips, so a refused case survives a save");
            check(kind_from(kind_name(Kind::Replied)) == Kind::Replied,
                  "and Kind::Replied does, so the history of one survives too");
            check(answer_from("what-they-said") == Answer::None,
                  "an answer nobody recognises decodes to None rather than to a "
                  "guess about what a company meant");
        }

        std::printf("\nan unfiled case is not overdue, however long it sits\n");
        {
            Journal j;
            Case k = mkcase("c-unfiled", "acme");   // Found, never asked
            const Chase ch = chase_for(k, j, &law, today);
            check(ch.standing == Standing::Unfiled,
                  "a listing nobody has asked about has no clock running");
            check(ch.due_on.empty() && ch.days_left == 0,
                  "and carries no deadline for anything to render");
        }

        std::printf("\nthe clock, and the day it runs out\n");
        {
            Journal j;
            Case k = filed_case("c-clock");
            j.push_back(row(k, Kind::Filed, "2026-06-01"));

            check(chase_for(k, j, &law, "2026-07-01").standing == Standing::Waiting,
                  "inside the window it is waiting");
            check(chase_for(k, j, &law, "2026-07-01").days_left == 15,
                  "and says how many days they have left");
            check(chase_for(k, j, &law, "2026-07-16").standing == Standing::Waiting,
                  "on the deadline itself it is still waiting -- they have the day");
            check(chase_for(k, j, &law, "2026-07-16").days_left == 0,
                  "with zero days left, which is not the same as no deadline");
            check(chase_for(k, j, &law, "2026-07-17").standing == Standing::Overdue,
                  "the day after, it is overdue");
            check(chase_for(k, j, &law, today).days_left == -38,
                  "and the number goes negative rather than resetting -- 'how "
                  "long have they been late' is the sentence a complaint needs");
            check(chase_for(k, j, &law, today).elapsed == 83,
                  "elapsed is a second number and not a sign convention on the "
                  "first, because Untimed has a duration and no deadline");
            check(chase_for(k, j, &law, today).statute_id == "us-xx-test",
                  "and the row that set the deadline rides along, so a follow-up "
                  "cites the law that was in force and not the one that is");
        }

        std::printf("\nno law, no deadline -- and no invented one\n");
        {
            Journal j;
            Case k = filed_case("c-untimed");
            j.push_back(row(k, Kind::Filed, "2026-06-01"));

            const Chase ch = chase_for(k, j, nullptr, today);
            check(ch.standing == Standing::Untimed,
                  "an unrepresented jurisdiction produces Untimed, never Overdue");
            check(ch.due_on.empty(),
                  "with no due date, because there is not one to print");
            check(ch.elapsed == 83,
                  "and still reports the days elapsed, which is the honest half "
                  "of the sentence and the one that makes the missing statute "
                  "row visible in the product");
            check(!standing_needs_you(Standing::Untimed),
                  "it does not join the queue: nobody is late, so there is "
                  "nobody to chase");

            Statute silent = law;
            silent.respond_days = 0;
            check(chase_for(k, j, &silent, today).standing == Standing::Untimed,
                  "a statute row that states no deadline is the same as no row, "
                  "and a zero must never render as 'due immediately'");
        }

        std::printf("\nthe three replies that are not answers\n");
        {
            Journal j;
            Case k = filed_case("c-ack");
            j.push_back(row(k, Kind::Filed, "2026-06-01"));
            Entry ack = row(k, Kind::Replied, "2026-06-10");
            ack.answer = Answer::Acknowledged;
            j.push_back(ack);

            check(chase_for(k, j, &law, today).standing == Standing::Overdue,
                  "an acknowledgement does not stop the clock -- 'we received "
                  "your request' is the cheapest thing a business can send and "
                  "an app that treated it as an answer would be the instrument "
                  "of running the clock out");

            Entry ext = row(k, Kind::Replied, "2026-07-02");
            ext.answer = Answer::Extended;
            j.push_back(ext);
            const Chase e = chase_for(k, j, &law, today);
            check(e.standing == Standing::Waiting && e.extended,
                  "claiming the statutory extension moves the deadline and the "
                  "case is not overdue any more -- fail closed applies to their "
                  "rights too");
            check(e.due_on == "2026-08-30",
                  "and the deadline in force is the extended one");

            Entry ack2 = row(k, Kind::Replied, "2026-07-20");
            ack2.answer = Answer::Acknowledged;
            j.push_back(ack2);
            check(chase_for(k, j, &law, today).extended,
                  "the extension is STICKY: a later acknowledgement does not "
                  "quietly revert the deadline to the short one and make a "
                  "business late on a clock it was entitled to lengthen");

            Journal v;
            v.push_back(row(k, Kind::Filed, "2026-06-01"));
            Entry ver = row(k, Kind::Replied, "2026-06-10");
            ver.answer = Answer::Verification;
            v.push_back(ver);
            check(chase_for(k, v, &law, today).standing == Standing::Stalled,
                  "'prove who you are' is Stalled and not Overdue -- the ball is "
                  "the user's, and rendering it as a late business would send "
                  "somebody to complain about a letter they never answered");
            check(standing_needs_you(Standing::Stalled),
                  "it still needs a person, because it is the person's move");
        }

        std::printf("\nrefusal, which is often the correct answer\n");
        {
            Journal j;
            Case k = filed_case("c-no");
            j.push_back(row(k, Kind::Filed, "2026-06-01"));
            Entry no = row(k, Kind::Replied, "2026-06-20");
            no.answer = Answer::Refused;
            no.refusal = Refusal::Exempt;
            j.push_back(no);

            const Chase ch = chase_for(k, j, &law, today);
            check(ch.standing == Standing::Refused,
                  "a refusal stops the clock -- the answer came, it was no, and "
                  "a case waiting for an answer that already arrived is the app "
                  "failing to read its own mail");
            check(ch.refusal == Refusal::Exempt,
                  "and carries the ground, because a lawful FCRA exemption and a "
                  "bare stonewall are opposite events");

            const Case after = apply_replied(k, Answer::Refused, Refusal::Exempt, today);
            check(after.status == Status::Refused,
                  "the case records it too, so the row reads correctly without "
                  "anybody opening the history");
            check(caseload_validate(Caseload{after}).empty(),
                  "and validates -- a refusal carries the requested date it was "
                  "measured from");
            Case forged = after;
            forged.requested.clear();
            check(!caseload_validate(Caseload{forged}).empty(),
                  "while one without it does not: you cannot be refused "
                  "something you never asked for");
            const Case looked =
                apply_check(after, Outcome::NotFound, Reason::None, today, 45);
            check(promotion_for(looked, PromotionRule{1, false}) == Promotion::Removed,
                  "and a refused case is still promotable, because they may take "
                  "it down anyway and our own eyes outrank their letter");
        }

        std::printf("\na confirmation is not a removal. It is a reason to look.\n");
        {
            Journal j;
            Case k = filed_case("c-claim");
            j.push_back(row(k, Kind::Filed, "2026-06-01"));

            const Case after = apply_replied(k, Answer::Confirmed, Refusal::None, today);
            check(after.status == Status::Requested,
                  "'we have removed your record' does NOT move the case to "
                  "Removed -- that claim is the thing this entire program exists "
                  "to distrust");
            check(after.provenance == Provenance::BrokerClaim,
                  "it is recorded as what it is: a claim, attributed");
            check(after.next_check == today,
                  "and what it earns is a check, scheduled for today. The "
                  "broker's word is not believed; it is scheduled.");
            check(after.outcome == k.outcome && after.last_verified == k.last_verified,
                  "no outcome and no verification date move: a letter is not a "
                  "look at a page");

            Case verified = k;
            verified.provenance = Provenance::SelfVerified;
            verified.last_verified = "2026-07-01";
            check(apply_replied(verified, Answer::Confirmed, Refusal::None, today)
                          .provenance == Provenance::SelfVerified,
                  "and a claim never writes over our own clean fetch, the same "
                  "way apply_promotion overwrites a claim and not the reverse");

            Entry conf = row(k, Kind::Replied, "2026-06-20");
            conf.answer = Answer::Confirmed;
            j.push_back(conf);
            check(chase_for(after, j, &law, today).standing == Standing::Answered,
                  "before we have looked, the standing is Answered -- a check is "
                  "owed on it, not a person");
            check(!standing_needs_you(Standing::Answered),
                  "so it stays out of the chase queue: apply_replied already put "
                  "it in caseload_due, and counting it twice would teach the user "
                  "that the chase line is noise");
        }

        std::printf("\nthe sentence this program was built to print\n");
        {
            Journal j;
            Case k = filed_case("c-liar");
            j.push_back(row(k, Kind::Filed, "2026-06-01"));
            Entry conf = row(k, Kind::Replied, "2026-06-20");
            conf.answer = Answer::Confirmed;
            j.push_back(conf);

            // A wall after the claim. Not a contradiction, and this is the
            // guard the whole standing hangs on.
            Entry walled = row(k, Kind::Checked, "2026-06-25");
            walled.outcome = Outcome::Indeterminate;
            walled.reason = Reason::EgressBlocked;
            j.push_back(walled);
            check(chase_for(k, j, &law, today).standing == Standing::Answered,
                  "a wall after the claim is NOT a contradiction -- Indeterminate "
                  "is us failing to see, and no company gets called a liar "
                  "because a CDN refused our exit address");

            // A sighting BEFORE the claim is not one either.
            Journal early;
            early.push_back(row(k, Kind::Filed, "2026-06-01"));
            Entry before = row(k, Kind::Checked, "2026-06-05");
            before.outcome = Outcome::Listed;
            early.push_back(before);
            early.push_back(conf);
            check(chase_for(k, early, &law, today).standing == Standing::Answered,
                  "and neither is a sighting from before they wrote: the record "
                  "was there, then they said they took it down, and nothing has "
                  "checked since");

            Entry seen = row(k, Kind::Checked, "2026-07-04");
            seen.outcome = Outcome::Listed;
            j.push_back(seen);
            const Chase ch = chase_for(k, j, &law, today);
            check(ch.standing == Standing::Contradicted,
                  "they said it was gone on the 20th and we fetched the live "
                  "page on the 4th and it was there. THAT is the product.");
            check(ch.contradicted_on == "2026-07-04" && ch.answered_on == "2026-06-20",
                  "and it carries both dates, because an accusation without them "
                  "asks to be believed on the same terms as the broker");
        }

        std::printf("\nthe queue, worst first\n");
        {
            Caseload load;
            Journal j;

            Case a = filed_case("c-a");    // overdue by 38
            Case b = filed_case("c-b");
            b.requested = "2026-07-01";    // overdue by 8
            Case c = filed_case("c-c");    // contradicted
            Case d = filed_case("c-d");    // stalled
            Case e = filed_case("c-e");    // refused
            Case f = mkcase("c-f", "acme");// unfiled
            Case g = filed_case("c-g");    // waiting: extended
            Case h = filed_case("c-h");
            h.status = Status::Removed;
            h.provenance = Provenance::SelfVerified;
            h.last_verified = "2026-07-01";

            for (const Case* k : {&a, &b, &c, &d, &e, &g, &h})
                j.push_back(row(*k, Kind::Filed, k->requested));

            Entry cc = row(c, Kind::Replied, "2026-06-20"); cc.answer = Answer::Confirmed;
            Entry cs = row(c, Kind::Checked, "2026-07-04"); cs.outcome = Outcome::Listed;
            Entry dv = row(d, Kind::Replied, "2026-06-20"); dv.answer = Answer::Verification;
            Entry er = row(e, Kind::Replied, "2026-06-20");
            er.answer = Answer::Refused; er.refusal = Refusal::Denied;
            Entry gx = row(g, Kind::Replied, "2026-07-02"); gx.answer = Answer::Extended;
            j.push_back(cc); j.push_back(cs); j.push_back(dv); j.push_back(er); j.push_back(gx);

            load = {a, b, c, d, e, f, g, h};

            const auto q = chase_queue(load, j, &law, today);
            check(q.size() == 5,
                  "five of the eight want a person; waiting, unfiled and closed "
                  "do not");
            check(q[0].c->id == "c-c" && q[0].chase.standing == Standing::Contradicted,
                  "the broker who said it was gone leads, because burying that "
                  "under routine overdue rows would hide the one thing this app "
                  "is for");
            check(q[1].c->id == "c-a" && q[2].c->id == "c-b",
                  "then the overdue, longest late first");
            check(q[3].chase.standing == Standing::Stalled &&
                      q[4].chase.standing == Standing::Refused,
                  "then the one waiting on the user, then the one already "
                  "answered no");

            const ChaseTally t = chase_tally(chase_all(load, j, &law, today));
            check(t.total == 8 && t.needs_you == 5,
                  "the tally counts every case and agrees with the queue about "
                  "how many of them need somebody");
            check(t.unfiled == 1 && t.waiting == 1 && t.overdue == 2 &&
                      t.stalled == 1 && t.refused == 1 && t.contradicted == 1 &&
                      t.closed == 1,
                  "and splits them out, so the cases page can say what it is "
                  "counting rather than showing one number");
        }

        std::printf("\nthe anchor a deadline runs from\n");
        {
            Case k = filed_case("c-anchor");
            Journal j;
            j.push_back(row(k, Kind::Filed, "2026-06-01"));
            Entry again = row(k, Kind::Filed, "2026-08-01");
            again.channel = Method::Email;
            j.push_back(again);
            check(chase_for(k, j, &law, today).filed_on == "2026-06-01",
                  "a second request is a follow-up: the clock runs from the "
                  "FIRST one, and an app that reset it would hand a broker a "
                  "fresh deadline for ignoring the last one");

            Journal none;
            check(chase_for(k, none, &law, today).filed_on == "2026-06-01",
                  "with the case's own copy as the fallback when the journal "
                  "line failed to write -- the one loss record_entry is "
                  "deliberately allowed to take without failing the user's act");

            Case bare = mkcase("c-bare", "acme");
            bare.status = Status::Requested;   // filed, and no date anywhere
            check(chase_for(bare, none, &law, today).standing == Standing::Unfiled,
                  "and a Requested case with no usable date reads as unfiled "
                  "rather than as overdue -- a broken row is caseload_validate's "
                  "to report, and the safe direction here accuses nobody");
        }

        std::printf("\nwhat a reply may and may not be attached to\n");
        {
            Case found = mkcase("c-found", "acme");
            check(apply_replied(found, Answer::Confirmed, Refusal::None, today)
                          .status == Status::Found,
                  "a reply to a request that never went out changes nothing -- "
                  "inventing a requested date to make one fit would forge the "
                  "anchor a statutory deadline runs from");

            Case gone = filed_case("c-gone");
            gone.status = Status::Abandoned;
            check(apply_replied(gone, Answer::Refused, Refusal::Denied, today)
                          .status == Status::Abandoned,
                  "and a closed case stays closed: a letter does not reopen a "
                  "decision, and silently doing so would lose the reason it shut");
        }

        std::printf("\nthe journal guards a reply the way it guards a check\n");
        {
            Case k = filed_case("c-guard");
            Entry e = entry_replied(k, Answer::Refused, Refusal::Exempt, today);
            check(e.kind == Kind::Replied && e.answer == Answer::Refused &&
                      e.refusal == Refusal::Exempt,
                  "entry_replied carries what was said and on what ground");
            check(e.outcome == Outcome::Never && e.reason == Reason::None,
                  "and no outcome, because a letter is not a look at a page");

            Entry drift = entry_replied(k, Answer::Acknowledged, Refusal::Denied, today);
            check(drift.refusal == Refusal::None,
                  "a ground offered with a non-refusal is dropped at the builder, "
                  "the same way a Reason is dropped from a clean Outcome");

            Journal j;
            e.seq = 1;
            j.push_back(e);
            check(journal_validate(j).empty(), "a well-formed reply validates");

            Entry silent = e;
            silent.answer = Answer::None; silent.refusal = Refusal::None;
            check(!journal_validate(Journal{silent}).empty(),
                  "a reply that cannot say what was said does not -- that is a "
                  "row recording only that somebody got mail");

            Entry groundless = e;
            groundless.refusal = Refusal::None;
            check(!journal_validate(Journal{groundless}).empty(),
                  "nor does a refusal with no ground");

            check(journal_last_reply(j, "c-guard") != nullptr &&
                      journal_last_reply(j, "nobody") == nullptr,
                  "and journal_last_reply finds the last thing they said, or "
                  "nothing at all");
        }

        std::printf("\nan older delr reading a newer journal\n");
        {
            // The forward-tolerance contract, exercised on the kind s18's header
            // could not have named. A binary that does not understand `replied`
            // must hand the row back unchanged rather than delete somebody's
            // proof that a broker refused them.
            const std::string f = tmp_path("delr_chase_journal.ndjson");
            std::filesystem::remove(f);
            std::ofstream out(f);
            out << R"({"seq":1,"date":"2026-06-20","case_id":"c-x","broker_id":"acme",)"
                << R"("kind":"replied","outcome":"never","reason":"none","from":"unknown",)"
                << R"("to":"unknown","provenance":"none","other_id":"","channel":"unknown",)"
                << R"("answer":"refused","refusal":"exempt"})" << "\n";
            out << R"({"seq":2,"date":"2026-06-21","case_id":"c-x","broker_id":"acme",)"
                << R"("kind":"withdrawn","answer":"none","refusal":"none"})" << "\n";
            out.close();

            int skipped = 0;
            const Journal j = journal_load(f, nullptr, &skipped);
            check(j.size() == 2 && skipped == 0, "both lines come back");
            check(j[0].kind == Kind::Replied && j[0].answer == Answer::Refused &&
                      j[0].refusal == Refusal::Exempt,
                  "the reply decodes with its answer and its ground");
            check(j[1].kind == Kind::Other && j[1].kind_raw == "withdrawn",
                  "and a kind from a future delr keeps its label rather than "
                  "flattening to 'other' and losing what it was");
            std::filesystem::remove(f);
        }
    }

    // ── core/Guide -- the app's account of itself ────────────────────────────
    //
    // A table of prose is an odd thing to check, and these checks are not
    // proofreading. They exist because the failure mode is specific and
    // silent: somebody adds a Topic, wires a widget to it, and the panel
    // renders blank -- which looks to a user exactly like a broken feature and
    // to a developer exactly like nothing.
    //
    // The last check is the one that matters most, and it is a check on a TYPE
    // rather than on a value: `guide_for` is data-free BECAUSE its only
    // parameter is a Topic, so the compiler enforces it and this records that
    // the enforcement is deliberate.
    trend_checks(check);   // core/Trend, in selftest_trend.cpp

    std::printf("\n\ncore/Guide -- what the app says about itself\n");
    {
        const std::vector<Topic> all = guide_topics();

        check(all.size() == 14, "every topic is listed");

        {
            bool titled = true, bodied = true, named = true;
            for (const Topic t : all) {
                const Guide g = guide_for(t);
                if (g.title.empty()) titled = false;
                if (g.body.size() < 40) bodied = false;
                if (std::string(topic_name(t)) == "unknown") named = false;
            }
            check(titled, "no topic renders a blank heading");
            check(bodied, "no topic renders a stub for a body");
            check(named,  "every topic has a stable identifier for the log");
        }

        {
            // Copy-paste is the way a table like this rots: a new leaf added by
            // duplicating its neighbour and half-edited reads plausibly and is
            // wrong. Distinct titles will not catch every case of it but it
            // catches the one that actually happens.
            std::vector<std::string> titles;
            for (const Topic t : all) titles.push_back(guide_for(t).title);
            std::sort(titles.begin(), titles.end());
            const bool distinct =
                std::adjacent_find(titles.begin(), titles.end()) == titles.end();
            check(distinct, "no two topics share a heading");
        }

        {
            // Steps are a procedure or they are absent. A one-step list is a
            // sentence wearing a number and belongs in the body.
            bool sane = true;
            for (const Topic t : all) {
                const Guide g = guide_for(t);
                if (g.steps.size() == 1) sane = false;
                for (const std::string& s : g.steps) if (s.empty()) sane = false;
            }
            check(sane, "a step list is either a real procedure or is empty");
        }

        {
            // The four leaves that exist to explain a REFUSAL. Each is a place
            // where the app deliberately does less than a user expects, and
            // s18/s19's finding was that an unexplained absence reads as a
            // broken feature. If one of these loses its caution, the absence
            // has gone silent again.
            const Topic refusals[] = {
                Topic::Roster,   // will not search 544 sites for you
                Topic::Check,    // a wall never rounds to removed
                Topic::Teach,    // no fetch button
                Topic::Reply,    // no paste box
            };
            bool spoken = true;
            for (const Topic t : refusals) if (guide_for(t).caution.empty()) spoken = false;
            check(spoken, "every deliberate absence still says so out loud");
        }

        {
            // The load-bearing one. The panel cannot leak because there is no
            // parameter through which anything about the user could arrive --
            // this asserts the signature rather than the output, and it fails
            // at COMPILE time if the signature ever widens.
            using DataFree = Guide (*)(Topic);
            DataFree fn = &guide_for;
            check(fn != nullptr,
                  "guide_for takes a topic and nothing else -- no case, no "
                  "profile, no journal can reach the panel");
        }

        {
            // The lifecycle leaf feeds the chart as well as the panel, and the
            // chart's whole point is the two lanes. Six stages: if somebody
            // trims one, the drawing and the words stop agreeing.
            const Guide g = guide_for(Topic::Lifecycle);
            check(g.steps.size() == 6, "the lifecycle still has its six stages");
        }
    }

    // ── core/Allowance -- what delr may do unprompted ────────────────────────
    std::printf("\n\ncore/Allowance -- what delr may do on its own\n");
    {
        const std::int64_t t0  = 1800000000;
        const std::int64_t day = 24 * 60 * 60;

        check(!allowance_in_force(Allowance{}, t0) &&
                  !allowance_may(Allowance{}, Act::Recheck, t0),
              "out of the box nothing is allowed");

        const Allowance week = allowance_grant(Reach::Watch, 7, t0);
        check(allowance_may(week, Act::Recheck, t0) &&
                  allowance_may(week, Act::Recheck, t0 + 7 * day - 1),
              "a week's grant holds for the week");
        check(!allowance_may(week, Act::Recheck, t0 + 7 * day) &&
                  allowance_expired(week, t0 + 7 * day),
              "and stops on the second it runs out");
        check(!allowance_may(week, Act::Recheck, t0 - 1),
              "winding the clock back does not stretch it");

        const Allowance standing = allowance_grant(Reach::Watch, 0, t0);
        check(allowance_may(standing, Act::Recheck, t0 + 4000 * day) &&
                  !allowance_expired(standing, t0 + 4000 * day),
              "a standing grant lasts until it is taken back");
        check(!allowance_in_force(allowance_grant(Reach::Ask, 0, t0), t0),
              "granting nothing for ever is still nothing");

        {
            Allowance lost = week;
            lost.until = 0;
            check(!allowance_in_force(lost, t0 + 1),
                  "a grant that lost its end date is void, not endless");
            Allowance far = week;
            far.until = t0 + 5000 * day;
            check(!allowance_in_force(far, t0 + 1),
                  "nor is an end date nobody could have picked honoured");
        }

        check(!allowance_may(week, Act::SendFollowUp, t0),
              "permission to recheck is not permission to send");
        {
            const Allowance f = allowance_grant(Reach::FollowUp, 7, t0);
            check(allowance_may(f, Act::SendFollowUp, t0) &&
                      allowance_may(f, Act::Recheck, t0) &&
                      !allowance_may(f, Act::SendFollowUp, t0 + 8 * day),
                  "follow-ups include rechecking, and end with the grant");
        }

        // The pump.
        const std::string f = tmp_path("delr_allowance.json");
        std::filesystem::remove(f);
        std::string err;
        check(allowance_load(f, &err).reach == Reach::Ask && err.empty(),
              "no file is no permission, and not an error");
        check(allowance_save(f, week), "a grant saves");
        {
            const Allowance b = allowance_load(f, &err);
            check(err.empty() && b.reach == week.reach && b.until == week.until &&
                      b.granted_at == week.granted_at && !b.standing,
                  "and comes back the same");
            const auto perms = std::filesystem::status(f).permissions();
            check((perms & (std::filesystem::perms::group_all |
                            std::filesystem::perms::others_all)) ==
                      std::filesystem::perms::none,
                  "readable and writable by its owner only");
        }
        for (const char* bad :
             {"{", "[]", "{\"allowance\":{}}",
              "{\"allowance\":{\"reach\":\"watch\",\"granted_at\":1,"
              "\"standing\":\"yes\"}}",
              "{\"allowance\":{\"reach\":\"full\",\"granted_at\":1,"
              "\"standing\":true}}"}) {
            { std::ofstream(f) << bad; }
            check(!allowance_in_force(allowance_load(f), t0),
                  std::string("damaged file allows nothing: ") + bad);
        }
        std::filesystem::remove(f);

        // Which listing is next.
        {
            PageRule plain;  plain.broker_id = "plain";
            PageRule needy;  needy.broker_id = "needy";  needy.needs_needle = true;
            PageRule funnel; funnel.broker_id = "funnel"; funnel.funnel_only = true;
            const PageRules rules{plain, needy, funnel};
            Caseload c{mkcase("a", "plain"), mkcase("b", "needy"),
                       mkcase("c", "funnel"), mkcase("d", "ruleless"),
                       mkcase("e", "plain")};
            c[1].next_check = "2026-02-01";   // the most overdue
            c[4].next_check = "2026-09-01";   // not due
            const std::string now = "2026-03-02";

            const Case* k = allowance_next_recheck(week, c, rules, true, {}, now, t0);
            check(k && k->id == "b", "the most overdue readable listing goes first");
            k = allowance_next_recheck(week, c, rules, false, {}, now, t0);
            check(k && k->id == "a",
                  "with no profile, a page that needs one is not visited");
            check(!allowance_next_recheck(week, c, rules, true, {"a", "b"}, now, t0),
                  "nothing is visited twice, unreadable, or before it is due");
            check(!allowance_next_recheck(Allowance{}, c, rules, true, {}, now, t0) &&
                      !allowance_next_recheck(week, c, rules, true, {}, now, t0 + 8 * day),
                  "and without a live grant there is no next listing");
            check(allowance_left_for_you(c, rules, true, now) == 2 &&
                      allowance_left_for_you(c, rules, false, now) == 3,
                  "what is left for the person is counted");
        }

        // The history says who started it.
        {
            const std::string jf = tmp_path("delr_allowance_journal.ndjson");
            std::filesystem::remove(jf);
            Case k = mkcase("a", "plain");
            k.outcome = Outcome::Listed;
            Entry mine = entry_checked(k, "2026-03-02");
            Entry its  = entry_checked(k, "2026-03-02");
            its.unattended = true;
            journal_record(jf, mine);
            journal_record(jf, its);
            const Journal j = journal_load(jf);
            check(j.size() == 2 && !j[0].unattended && j[1].unattended,
                  "a check delr started is marked as delr's in the history");
            std::filesystem::remove(jf);
        }
    }

    // ── core/Landing -- what a finished check changes ────────────────────────
    std::printf("\n\ncore/Landing -- what a finished check changes\n");
    {
        const std::string d1 = "2026-03-02", d2 = "2026-04-16", d3 = "2026-05-31";
        Caseload c{mkcase("a", "plain")};
        c[0].status = Status::Requested;

        Landing l = land_check(c, "a", true, PageVerdict::Present, d1, 45, true);
        check(l.found && l.entries.size() == 1 &&
                  l.entries[0].kind == Kind::Declined && l.entries[0].unattended &&
                  c[0].consecutive_failures == 0 && c[0].outcome != Outcome::Listed,
              "our own outage is recorded as declined, whatever the page slot held");

        l = land_check(c, "a", false, PageVerdict::Absent, d1, 45, false);
        check(l.entries.size() == 1 && l.promotion == Promotion::None &&
                  c[0].status == Status::Requested,
              "one clean absence is not a removal");
        l = land_check(c, "a", false, PageVerdict::Absent, d2, 45, true);
        check(l.promotion == Promotion::Removed && c[0].status == Status::Removed &&
                  l.entries.size() == 2 && l.entries[0].kind == Kind::Checked &&
                  l.entries[1].kind == Kind::Changed &&
                  l.entries[1].from == Status::Requested,
              "the second is, and the sighting is written before the belief");

        l = land_check(c, "a", false, PageVerdict::Present, d3, 45, true);
        check(!l.successor_id.empty() && c.size() == 2 &&
                  c[0].status == Status::Relisted && l.entries.size() == 3 &&
                  l.entries[1].other_id == l.successor_id &&
                  l.entries[2].kind == Kind::Opened,
              "a listing that comes back closes the old case and opens a new one");
        check(!land_check(c, "nobody", false, PageVerdict::Present, d3, 45, true).found &&
                  c.size() == 2,
              "a case that is gone changes nothing");
    }
    {
        const std::string f = tmp_path("delr_selftest.lock");
        delr::StateLock window(f), timer(f);
        check(window.try_acquire() && !timer.try_acquire(),
              "while the window holds the state files a timed run stands down");
        window.release();
        check(timer.try_acquire(), "and gets its turn once the window closes");
        std::filesystem::remove(f);
    }

    // ── core/Mail -- what delr may send, and to whom ─────────────────────────
    std::printf("\n\ncore/Mail -- the mailbox, the follow-up and the wire\n");
    {
        const std::int64_t t0 = 1800000000;
        MailSettings s;
        s.address = "removals@example.net";
        s.server  = "smtp.example.net";
        check(mail_settings_validate(s).empty(), "a plain mailbox validates");
        check(!mail_settings_validate(MailSettings{}).empty(), "an empty one does not");
        for (const char* bad : {"a b@x.net", "a@x.net\r\nRCPT TO:<z@z.net>", "a@b@c.net",
                                "<a@x.net>", "a@x.net,b@x.net", "@x.net", "a@net"}) {
            MailSettings b = s;
            b.address = bad;
            check(!mail_settings_validate(b).empty(),
                  "an address that could carry a second command is refused");
        }
        {
            MailSettings b = s;
            b.port = 25;
            check(!mail_settings_validate(b).empty(), "the unencrypted port is refused");
            b = s;
            b.server = "smtp.example.net/evil";
            check(!mail_settings_validate(b).empty(), "a server is a name and no more");
        }
        check(mail_server_guess("Someone@GMAIL.com").host == "smtp.gmail.com" &&
                  mail_server_guess("a@icloud.com").host == "smtp.mail.me.com" &&
                  mail_server_guess("a@icloud.com").port == 587 &&
                  mail_server_guess("a@example.net").host.empty(),
              "a known provider's server is filled in, an unknown one is not guessed");

        Profile p;
        p.full_name     = "Zoë Example";
        p.contact_email = "home@example.org";
        p.emails        = {"home@example.org"};
        p.residency     = "US-CA";
        {
            MailSettings home = s;
            home.address = "Home@example.org";
            check(mail_settings_notes(home, p).size() == 1 &&
                      mail_settings_notes(s, p).empty(),
                  "an everyday address is pointed out");
        }
        {
            const std::string f = tmp_path("delr_mail.json");
            std::filesystem::remove(f);
            check(mail_settings_save(f, s) &&
                      mail_settings_load(f).address == s.address &&
                      mail_settings_load(f).port == 465,
                  "the settings round-trip");
            std::filesystem::remove(f);
        }

        {
            // An alias, signed in to as the account behind it.
            const std::string secret = "main.account@example.com";
            MailSettings a = s;
            check(a.login() == a.address, "with no sign-in name the address is used");
            a.sign_in = secret;
            check(mail_settings_validate(a).empty() && a.login() == secret,
                  "an alias can be signed in to under another name");
            MailSettings bad = a;
            bad.sign_in = std::string("x\0y", 3);
            check(!mail_settings_validate(bad).empty(),
                  "a sign-in name that could carry a second field is refused");

            MailSettings ic;
            ic.address = "alias@icloud.com";
            ic.server  = "smtp.mail.me.com";
            ic.port    = 587;
            const MailNext early = mail_next({}, ic, true);
            const bool asks = !mail_sign_in_note(ic).empty() && !early.can_save &&
                              early.text.find("sign in with") != std::string::npos;
            check(asks, "an iCloud address cannot be saved with the sign-in left empty");
            check(mail_next(ic, ic, false).can_test,
                  "but one saved that way earlier still works");
            ic.sign_in = ic.address;
            check(mail_next({}, ic, true).can_save,
                  "the same address twice is an answer");
            ic.sign_in = "someone@gmail.com";
            const bool warns = !mail_sign_in_note(ic).empty();
            ic.sign_in = "someone@me.com";
            check(warns && mail_sign_in_note(ic).empty() && mail_sign_in_note(s).empty(),
                  "an Apple Account name elsewhere is pointed out");

            MailSettings moved = s, bare = s;
            moved.server = "mail.example.net";
            bare.server.clear();
            check(mail_next({}, {}, false).text.empty() &&
                      mail_next(s, s, false).text.empty() && mail_next(s, s, false).can_test,
                  "nothing to explain before anything is typed, or once it is saved");
            check(mail_next({}, s, false).text.find("app password") != std::string::npos &&
                      !mail_next({}, s, false).can_save && mail_next({}, s, true).can_save &&
                      mail_next(s, moved, false).can_save && !mail_next(s, moved, false).can_test,
                  "the step before a test is named");
            check(mail_next({}, bare, true).text.find("SMTP") != std::string::npos,
                  "a missing server says where to find it");
            check(mail_next(s, a, false).text.find("password again") != std::string::npos &&
                      !mail_next(s, a, false).can_save && mail_next(s, a, true).can_save,
                  "a changed sign-in says it needs the password again");
            check(mail_password_help("a@icloud.com").find("account.apple.com") != std::string::npos &&
                      mail_password_help("a@gmail.com").find("google.com") != std::string::npos,
                  "the password steps are the ones for this provider");

            const std::string f = tmp_path("delr_mail2.json");
            std::filesystem::remove(f);
            check(mail_settings_save(f, a) && mail_settings_load(f).sign_in == secret &&
                      std::filesystem::status(f).permissions() ==
                          (std::filesystem::perms::owner_read |
                           std::filesystem::perms::owner_write),
                  "the sign-in name is kept, in a file only its owner can read");
            std::filesystem::remove(f);

            // Even when the private address is the profile's own contact address.
            Profile q = p;
            q.contact_email = secret;
            q.emails        = {secret};
            Statute l;
            l.id = "ca"; l.name = "Act"; l.jurisdiction = "US-CA"; l.respond_days = 45;
            const Broker c  = mk("acme", Method::Email);
            const Case   kc = mkcase("a", "acme");
            const MailRoute route = mail_route(a, c);
            ComposeOptions everything;
            everything.include_emails = true;
            const Request r = compose_request(mail_profile(q, route, a), c, kc, &l,
                                              "2026-03-01", everything);
            const OutMail fu = compose_follow_up(q, a, c, kc, l, "2026-03-01", "2026-04-15");
            const OutMail t  = compose_test(a);
            bool clean = r.body.find(secret) == std::string::npos &&
                         r.subject.find(secret) == std::string::npos;
            for (const OutMail& o : {fu, t})
                for (const std::string& part :
                     {o.route.from, o.route.to, o.from_name, o.subject, o.body,
                      mail_wire(o, "D", "id").substr(0, 400)})
                    if (part.find(secret) != std::string::npos ||
                        part.find("example.com") != std::string::npos)
                        clean = false;
            check(route.from == s.address && clean,
                  "no request, follow-up or test carries the sign-in name");
            check(t.body.find(a.address) != std::string::npos &&
                      t.body.find("full headers") != std::string::npos,
                  "the test says which address a company sees, and what to look for");
        }

        Broker b = mk("acme", Method::Email);
        check(mail_route(s, b).ok() && mail_route(s, b).to == b.opt_out_email,
              "a company that takes email has a route");
        {
            Broker c = b;
            c.closed = true;
            check(!mail_route(s, c).ok() && !mail_route(s, mk("w", Method::Web)).ok() &&
                      !mail_route(MailSettings{}, b).ok(),
                  "a closed company, a web form or no mailbox has none");
        }

        Statute law;
        law.id = "ca"; law.name = "California Consumer Privacy Act";
        law.jurisdiction = "US-CA"; law.respond_days = 45; law.extension_days = 45;

        Case k = mkcase("a", "acme");
        {
            const Request r = compose_request(mail_profile(p, mail_route(s, b), s), b, k,
                                              &law, "2026-03-01");
            check(r.body.find(s.address) != std::string::npos &&
                      r.body.find("home@example.org") == std::string::npos,
                  "a request delr sends gives the mailbox and not the home address");
        }

        const OutMail m = compose_follow_up(p, s, b, k, law, "2026-03-01", "2026-04-15");
        check(m.route.ok() && m.body.find("2026-03-01") != std::string::npos &&
                  m.body.find("2026-04-15") != std::string::npos &&
                  m.body.find(k.url) != std::string::npos,
              "a follow-up says what was asked, when, and by when");
        check(m.body.find("home@example.org") == std::string::npos,
              "and discloses nothing the first request did not");

        {
            OutMail evil = m;
            evil.subject   = "hi\r\nBcc: everyone@example.net";
            evil.from_name = "A \"B\" \r\nX-Bad: 1";
            const std::string w = mail_wire(evil, "Mon, 01 Jan 2026 00:00:00 +0000", "id");
            check(w.find("\r\nBcc:") == std::string::npos &&
                      w.find("\r\nX-Bad:") == std::string::npos,
                  "a line break in a header cannot add another header");
            const std::string n = mail_wire(m, "Mon, 01 Jan 2026 00:00:00 +0000", "id");
            bool ascii = true, lines = true;
            std::size_t at = 0;
            while (at < n.size()) {
                const std::size_t e = n.find("\r\n", at);
                if (e == std::string::npos) { lines = false; break; }
                if (e - at > 120) lines = false;
                at = e + 2;
            }
            for (unsigned char c : n) if (c >= 0x80) ascii = false;
            check(ascii && lines, "the message is plain ASCII in short lines");
            check(n.find("@example.net>\r\nMIME") != std::string::npos,
                  "and its id carries the mailbox's domain, not this computer's name");
        }

        // When a follow-up is owed.
        const Allowance ok = allowance_grant(Reach::FollowUp, 7, t0);
        const Roster roster{b};
        k.status = Status::Requested;
        k.requested = "2026-03-01";
        const Caseload c{k};
        auto row = [&](MailKind mk_, Delivery d, const char* on) {
            return entry_mailed(k, mk_, d, on);
        };
        const Journal sent{row(MailKind::Request, Delivery::Trying, "2026-03-01"),
                           row(MailKind::Request, Delivery::Accepted, "2026-03-01"),
                           entry_filed(k, Method::Email, "2026-03-01")};
        auto owed = [&](const Journal& j, const char* today, const Statute* l) {
            return mail_next_follow_up(ok, c, roster, j, s, l, today, t0) != nullptr;
        };
        check(owed(sent, "2026-04-16", &law), "a missed deadline is owed a follow-up");
        check(!owed(sent, "2026-04-15", &law), "the deadline day itself is not missed");
        check(!owed(sent, "2026-04-16", nullptr), "with no law there is no deadline to miss");
        check(!mail_next_follow_up(allowance_grant(Reach::Watch, 7, t0), c, roster, sent, s,
                                   &law, "2026-04-16", t0),
              "nothing goes without permission to send");
        check(!owed({entry_filed(k, Method::Email, "2026-03-01")}, "2026-04-16", &law),
              "a request the user sent themselves is not chased from another address");
        {
            Journal j = sent;
            j.push_back(entry_replied(k, Answer::Refused, Refusal::Denied, "2026-03-20"));
            check(!owed(j, "2026-04-16", &law), "a recorded answer stops it");
            j = sent;
            j.push_back(entry_replied(k, Answer::Extended, Refusal::None, "2026-04-10"));
            check(!owed(j, "2026-04-16", &law) && owed(j, "2026-05-31", &law),
                  "a claimed extension moves it");
        }
        for (Delivery d : {Delivery::Trying, Delivery::Accepted, Delivery::Unknown}) {
            Journal j = sent;
            j.push_back(row(MailKind::FollowUp, Delivery::Trying, "2026-04-16"));
            if (d != Delivery::Trying) j.push_back(row(MailKind::FollowUp, d, "2026-04-16"));
            check(!owed(j, "2026-06-30", &law),
                  std::string("never a second one after: ") + delivery_name(d));
        }
        {
            Journal j = sent;
            j.push_back(row(MailKind::FollowUp, Delivery::NotSent, "2026-04-16"));
            check(!owed(j, "2026-04-16", &law) && owed(j, "2026-04-17", &law),
                  "one that never left is tried another day, not again today");
            j = sent;
            for (const char* on : {"2026-04-16", "2026-04-17", "2026-04-18"})
                j.push_back(row(MailKind::FollowUp, Delivery::Refused, on));
            check(!owed(j, "2026-04-19", &law), "three refusals and it stops");
        }
        {
            Caseload gone = c;
            gone[0].outcome = Outcome::NotFound;
            check(!mail_next_follow_up(ok, gone, roster, sent, s, &law, "2026-04-16", t0),
                  "a listing that already looks gone is not chased");
            Journal j = sent;
            for (int i = 0; i < kMaxFollowUpsPerDay; ++i) {
                Entry e = row(MailKind::FollowUp, Delivery::Trying, "2026-04-16");
                e.case_id = "other" + std::to_string(i);
                j.push_back(e);
            }
            check(!owed(j, "2026-04-16", &law) && owed(j, "2026-04-17", &law),
                  "there is a daily limit");
        }
        {
            const std::string f = tmp_path("delr_mail_journal.ndjson");
            std::filesystem::remove(f);
            for (Entry e : sent) journal_record(f, e);
            const Journal j = journal_load(f);
            check(j.size() == 3 && j[1].mail == MailKind::Request &&
                      j[1].delivery == Delivery::Accepted && journal_validate(j).empty(),
                  "the history says what was sent and how it ended");
            std::ifstream in(f);
            const std::string all((std::istreambuf_iterator<char>(in)), {});
            check(all.find('@') == std::string::npos, "and holds no address");
            std::filesystem::remove(f);
            check(delivery_from("something-newer") == Delivery::Unknown,
                  "an ending from a newer delr reads as maybe sent");
        }
        check(mail_unresolved_on({row(MailKind::Request, Delivery::Trying, "2026-03-01")},
                                 "a") == "2026-03-01" &&
                  mail_unresolved_on(sent, "a").empty(),
              "a send with no known ending is remembered");

        const auto r = delr::net::send_mail(m, s, "pw", EgressPolicy{}, 0);
        check(r.error != delr::net::MailError::None && r.delivery == Delivery::NotSent,
              "with no tunnel configured, mail does not go");
    }

    // ── core/Notices -- whose work is in this binary ─────────────────────────
    //
    // The failure mode these guard is silent and legal rather than cosmetic:
    // somebody links a library, the build goes green, the window still lists
    // eight things, and the distribution is out of compliance with a licence
    // nobody re-read. A check cannot know what was linked -- but it can refuse
    // to let the SET change without a person looking.
    std::printf("\n\ncore/Notices -- whose work is in this binary\n");
    {
        const std::vector<Notice> all = notices();

        // The tripwire. If this fires, a dependency moved and the question is
        // not "what number goes here" -- it is whether the new one owes a
        // notice. Change the number only after adding it.
        check(all.size() == 9, "the dependency set has not changed unnoticed");

        {
            bool complete = true;
            for (const Notice& n : all)
                if (n.name.empty() || n.license.empty() || n.url.empty() ||
                    n.note.empty())
                    complete = false;
            check(complete, "every entry names itself, its licence and its home");
        }

        {
            // The one field the MIT and BSD-style licences actually REQUIRE be
            // reproduced. An attribution list missing a copyright line is not
            // a tidiness problem, it is the thing the licence asked for.
            bool attributed = true;
            for (const Notice& n : all) if (n.copyright.empty()) attributed = false;
            check(attributed, "every entry carries the copyright line its licence asks for");
        }

        {
            std::vector<std::string> names;
            for (const Notice& n : all) names.push_back(n.name);
            std::sort(names.begin(), names.end());
            check(std::adjacent_find(names.begin(), names.end()) == names.end(),
                  "no library is listed twice");
        }

        {
            // The vendored one is the only entry whose obligation delr
            // discharges by SHIPPING the notice rather than by the user owning
            // the library. If it ever stops being marked vendored, the reason
            // needs to be a real one.
            int vendored = 0;
            for (const Notice& n : all) if (n.bond == Bond::Vendored) ++vendored;
            check(vendored == 1,
                  "exactly one dependency is carried inside this repository");
        }

        {
            const std::string t = notices_text();
            bool every_name_present = true;
            for (const Notice& n : all)
                if (t.find(n.name) == std::string::npos) every_name_present = false;
            check(every_name_present,
                  "--notices renders every entry, so the window's content can be "
                  "read without a display");
            check(t.find("vendored") != std::string::npos,
                  "and explains what the bonds mean");
        }

        check(!vendored_json_version().empty(),
              "the vendored library reports its own version rather than a "
              "hardcoded string");
    }

    std::printf("\n%d pass / %d fail\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}

}  // namespace delr::selftest
