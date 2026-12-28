// The unattended check without a window. See the header.
#include "rundue.hpp"

#include "Keyring.hpp"
#include "Paths.hpp"
#include "StateLock.hpp"
#include "core/Allowance.hpp"
#include "core/Broker.hpp"
#include "core/Chase.hpp"
#include "core/Corrections.hpp"
#include "core/Landing.hpp"
#include "core/Mail.hpp"
#include "core/Profile.hpp"
#include "core/Statute.hpp"
#include "net/Mail.hpp"
#include "net/Check.hpp"
#include "net/Observer.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>

namespace delr::rundue {
namespace {

std::string today() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[16];
    std::strftime(buf, sizeof buf, "%Y-%m-%d", &tm);
    return buf;
}

std::int64_t monotonic_s() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

int stop(int code, const char* why) {
    std::printf("delr: %s\n", why);
    return code;
}

bool tunnel_ok(const core::EgressPolicy& policy) {
    const std::int64_t mono = monotonic_s();
    const core::Verdict v = core::egress_check(
        policy, net::preflight(policy, net::observer_config(policy), mono), mono);
    if (core::verdict_clear(v)) return true;
    std::printf("delr: tunnel check refused (%s), nothing touched\n",
                core::verdict_name(v));
    return false;
}

// Sends the one follow-up that is owed. -1 when there is none.
int follow_up(const core::Allowance& grant, const core::Caseload& cases,
              const core::Roster& roster, const core::Profile& profile,
              const core::EgressPolicy& policy, StateLock& lock, std::int64_t now_s) {
    const core::MailSettings mail = core::mail_settings_load(paths::mail_file());
    const core::Statutes statutes = core::statutes_load(paths::statutes_file());
    const core::Statute* law = core::statute_for(statutes, profile.residency);
    const core::Journal j = core::journal_load(paths::journal_file());
    const core::Case* k = core::mail_next_follow_up(grant, cases, roster, j, mail, law,
                                                    today(), now_s);
    const core::Broker* b = k ? core::roster_find(roster, k->broker_id) : nullptr;
    if (!b) return -1;
    const core::Chase c = core::chase_for(*k, j, law, today());
    const core::OutMail m =
        core::compose_follow_up(profile, mail, *b, *k, *law, c.filed_on, c.due_on);
    if (!m.route.ok()) return -1;

    // A dropped VPN is not a failed attempt; try again on the next call.
    if (!tunnel_ok(policy)) return 1;

    // Written before the connection opens. If it cannot be, nothing is sent.
    core::Entry e = core::entry_mailed(*k, core::MailKind::FollowUp,
                                       core::Delivery::Trying, today());
    e.unattended = true;
    if (!core::journal_record(paths::journal_file(), e))
        return stop(1, "the history cannot be written, nothing was sent");

    lock.release();
    const net::MailResult r = net::send_mail(m, mail, keyring::lookup(mail.address),
                                             policy, monotonic_s());
    // Written whether or not the window has opened meanwhile. The history is
    // only ever added to, and how a message ended is the row not to lose.
    lock.try_acquire();
    e.delivery = r.delivery;
    const bool kept = core::journal_record(paths::journal_file(), e);
    std::printf("delr: case:%s follow-up %s %s\n", k->id.c_str(),
                net::mail_error_name(r.error), core::delivery_name(r.delivery));
    if (!kept) return stop(1, "how it ended could not be written");
    return r.error == net::MailError::None ? 0 : 1;
}

}  // namespace

int run() {
    const std::int64_t now_s = static_cast<std::int64_t>(std::time(nullptr));

    // The permission first, before anything else is even read.
    std::string err;
    const core::Allowance grant = core::allowance_load(paths::allowance_file(), &err);
    if (!err.empty()) return stop(1, "the allowance file could not be read, so nothing is allowed");
    if (!core::allowance_may(grant, core::Act::Recheck, now_s))
        return stop(0, "not allowed to recheck on its own right now");

    StateLock lock(paths::lock_file());
    if (!lock.try_acquire()) return stop(0, "the window is open and does this itself");

    const core::EgressPolicy policy = core::egress_policy_load(paths::egress_file(), &err);
    if (!err.empty() || !core::egress_policy_validate(policy).empty())
        return stop(1, "the tunnel is not set up");

    const core::Caseload cases = core::caseload_load(paths::cases_file(), &err);
    if (!err.empty()) return stop(1, "the caseload could not be read");
    const core::PageRules rules =
        core::rules_merge(core::rules_load(paths::rules_file()),
                          core::rules_load(paths::rules_local_file()));
    const core::Profile profile = core::profile_load(paths::profile_file());

    // The roster with its corrections, as the window has it: a follow-up must go
    // to the corrected address.
    const core::Roster roster =
        core::corrections_apply(core::roster_load(paths::roster_file()),
                                core::corrections_load(paths::corrections_file()));

    // A follow-up first: it is owed to a date, and a recheck can wait a turn.
    if (const int sent = follow_up(grant, cases, roster, profile, policy, lock, now_s);
        sent >= 0)
        return sent;

    const core::Case* next = core::allowance_next_recheck(
        grant, cases, rules, !core::profile_is_empty(profile), {}, today(), now_s);
    if (!next) return stop(0, "nothing due that delr can read");
    const std::string id = next->id;

    // Let go before any network: somebody opening delr should not wait on it.
    lock.release();

    // Looked at once, before any listing is touched: a refused check
    // moves that listing to tomorrow, and a timer firing with the VPN down
    // would push the whole caseload back one by one.
    if (!tunnel_ok(policy)) return 1;

    // Can the result be kept? A visit whose result is lost leaves the listing
    // due, and the timer would send another one every time it fired.
    if (!std::ofstream(paths::cases_file(), std::ios::app) ||
        !std::ofstream(paths::journal_file(), std::ios::app))
        return stop(1, "the state files cannot be written, nothing was fetched");

    const core::Broker* b = core::roster_find(roster, next->broker_id);
    const int recheck = b ? std::max(1, b->recheck_days) : 45;

    const net::CheckResult r =
        net::run_check(next->url, policy, core::rules_find(rules, next->broker_id),
                       core::needles_for(profile), monotonic_s());
    if (!lock.try_acquire())
        return stop(0, "the window was opened meanwhile, so this result was dropped");

    // Read again: the file may have moved while the lock was down.
    core::Caseload fresh = core::caseload_load(paths::cases_file(), &err);
    if (!err.empty()) return stop(1, "the caseload could not be read back");
    core::Landing landed =
        core::land_check(fresh, id, r.ours, r.page, today(), recheck, true);
    if (!landed.found) return stop(0, "that case is gone, nothing recorded");

    bool kept = true;
    for (core::Entry& e : landed.entries)
        if (!core::journal_record(paths::journal_file(), e)) kept = false;
    const bool saved = core::caseload_save(paths::cases_file(), fresh);

    std::printf("delr: case:%s %s%s\n", id.c_str(),
                r.ours ? net::fetch_error_name(r.error) : core::page_verdict_name(r.page),
                landed.promotion == core::Promotion::Removed ? ", believed removed"
                : !landed.successor_id.empty()               ? ", it is back"
                                                             : "");
    if (!saved || !kept) return stop(1, "the result could not be fully saved");
    return 0;
}

}  // namespace delr::rundue
