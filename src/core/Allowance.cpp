#include "core/Allowance.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>

namespace delr::core {

using nlohmann::json;

const char* reach_name(Reach r) {
    switch (r) {
        case Reach::Ask:      return "ask";
        case Reach::Watch:    return "watch";
        case Reach::FollowUp: return "follow-up";
        case Reach::Full:     return "full";
    }
    return "ask";
}

Reach reach_from(const std::string& s) {
    if (s == "watch")     return Reach::Watch;
    if (s == "follow-up") return Reach::FollowUp;
    if (s == "full")      return Reach::Full;
    return Reach::Ask;
}

bool act_built(Act a) {
    switch (a) {
        case Act::Recheck:      return true;
        // delr has no way to send mail. Changing either of these to true is
        // what makes the matching choice appear, so do it last.
        case Act::SendFollowUp: return false;
        case Act::SendRequest:  return false;
    }
    return false;
}

bool reach_built(Reach r) {
    switch (r) {
        case Reach::Ask:      return true;
        case Reach::Watch:    return act_built(Act::Recheck);
        case Reach::FollowUp: return act_built(Act::Recheck) &&
                                     act_built(Act::SendFollowUp);
        case Reach::Full:     return act_built(Act::Recheck) &&
                                     act_built(Act::SendFollowUp) &&
                                     act_built(Act::SendRequest);
    }
    return false;
}

Allowance allowance_grant(Reach r, int days, std::int64_t now_s) {
    Allowance a;
    if (r == Reach::Ask) return a;
    a.reach      = r;
    a.granted_at = now_s;
    if (days <= 0) a.standing = true;
    else           a.until = now_s + static_cast<std::int64_t>(days) * 24 * 60 * 60;
    return a;
}

bool allowance_in_force(const Allowance& a, std::int64_t now_s) {
    if (a.reach == Reach::Ask || !reach_built(a.reach)) return false;
    // A clock before the moment of granting is wrong about one of the two, and
    // winding it back must not be a way to stretch a grant.
    if (a.granted_at <= 0 || now_s < a.granted_at) return false;
    if (a.standing) return true;
    if (a.until <= a.granted_at) return false;
    if (a.until - a.granted_at > kAllowanceMaxSeconds) return false;
    return now_s < a.until;
}

bool allowance_may(const Allowance& a, Act act, std::int64_t now_s) {
    if (!act_built(act) || !allowance_in_force(a, now_s)) return false;
    switch (act) {
        case Act::Recheck:
            return a.reach == Reach::Watch || a.reach == Reach::FollowUp ||
                   a.reach == Reach::Full;
        case Act::SendFollowUp:
            return a.reach == Reach::FollowUp || a.reach == Reach::Full;
        case Act::SendRequest:
            return a.reach == Reach::Full;
    }
    return false;
}

bool allowance_expired(const Allowance& a, std::int64_t now_s) {
    return a.reach != Reach::Ask && !a.standing && a.until > 0 && now_s >= a.until;
}

namespace {
bool worth_an_unasked_visit(const Case& k, const PageRules& rules, bool have_needles) {
    const PageRule* r = rules_find(rules, k.broker_id);
    if (!r || !rule_verifiable(r)) return false;
    return have_needles || !r->needs_needle;
}
}  // namespace

const Case* allowance_next_recheck(const Allowance& a, const Caseload& c,
                                   const PageRules& rules, bool have_needles,
                                   const std::set<std::string>& tried,
                                   const std::string& today, std::int64_t now_s) {
    if (!allowance_may(a, Act::Recheck, now_s)) return nullptr;
    for (const Case* k : caseload_due(c, today))
        if (!tried.count(k->id) && worth_an_unasked_visit(*k, rules, have_needles))
            return k;
    return nullptr;
}

int allowance_left_for_you(const Caseload& c, const PageRules& rules,
                           bool have_needles, const std::string& today) {
    int n = 0;
    for (const Case* k : caseload_due(c, today))
        if (!worth_an_unasked_visit(*k, rules, have_needles)) ++n;
    return n;
}

// ── Pump ─────────────────────────────────────────────────────────────────────

Allowance allowance_load(const std::string& file, std::string* error) {
    if (error) error->clear();
    std::ifstream in(file);
    if (!in) return {};

    // Built aside and returned only whole. A wrong-typed field throws, and the
    // half read before it must not come back as a grant.
    try {
        json j;
        in >> j;
        const json& o = j.at("allowance");
        Allowance a;
        a.reach      = reach_from(o.at("reach").get<std::string>());
        a.granted_at = o.value("granted_at", static_cast<std::int64_t>(0));
        a.until      = o.value("until", static_cast<std::int64_t>(0));
        a.standing   = o.value("standing", false);
        return a;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return {};
    }
}

bool allowance_save(const std::string& file, const Allowance& a) {
    if (!reach_built(a.reach)) return false;

    json o;
    o["reach"]      = reach_name(a.reach);
    o["granted_at"] = a.granted_at;
    o["until"]      = a.until;
    o["standing"]   = a.standing;
    json j;
    j["version"]   = 1;
    j["allowance"] = std::move(o);

    // 0600 before the first byte, like every other state file. Nothing personal
    // in this one, but a file that decides what delr may do is not one another
    // account should be able to write.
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

}  // namespace delr::core
