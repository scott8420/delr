#include "core/Corrections.hpp"

#include "core/Case.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <set>

using json = nlohmann::json;

namespace delr::core {
namespace {

// What is wrong with one entry on its own terms. Shared by the validator and
// the applier so the two cannot disagree about what is usable.
std::vector<std::string> entry_problems(const Correction& c) {
    std::vector<std::string> p;
    if (c.broker_id.empty())      p.push_back("empty broker_id");
    if (c.replaces_email.empty()) p.push_back("no replaces_email, so it could never expire");

    if (c.closed) {
        if (!c.opt_out_email.empty() || !c.opt_out_url.empty())
            p.push_back("method 'closed' withdraws every channel, so it cannot give one");
    } else if (c.method == Method::Web) {
        if (c.opt_out_url.rfind("https://", 0) != 0)
            p.push_back("method 'web' needs an https opt_out_url");
        if (!c.opt_out_email.empty())
            p.push_back("method 'web' withdraws the address, so it cannot also give one");
    } else if (c.method == Method::Email) {
        if (c.opt_out_email.find('@') == std::string::npos)
            p.push_back("method 'email' needs an opt_out_email");
        if (!c.opt_out_email.empty() && c.opt_out_email == c.replaces_email)
            p.push_back("replaces an address with itself");
    } else {
        p.push_back("method must be 'web', 'email' or 'closed'");
    }

    if (c.basis == Basis::Unknown) p.push_back("basis must be 'company' or 'reported'");
    if (c.source.empty())          p.push_back("no source");
    if (!date_valid(c.reviewed))   p.push_back("reviewed is not a date");
    return p;
}

}  // namespace

const char* basis_name(Basis b) {
    switch (b) {
        case Basis::Company:  return "company";
        case Basis::Reported: return "reported";
        case Basis::Unknown:  return "unknown";
    }
    return "unknown";
}

Basis basis_from(const std::string& s) {
    if (s == "company")  return Basis::Company;
    if (s == "reported") return Basis::Reported;
    return Basis::Unknown;
}

Roster corrections_apply(const Roster& r, const Corrections& c, CorrectionReport* rep) {
    Roster out = r;
    std::set<std::string> done;   // first entry for a broker wins; see validate
    for (const auto& k : c) {
        if (!entry_problems(k).empty() || !done.insert(k.broker_id).second) continue;

        const auto it = std::find_if(out.begin(), out.end(), [&](const Broker& b) {
            return b.id == k.broker_id;
        });
        if (it == out.end()) {
            if (rep) rep->unknown.push_back(k.broker_id);
            continue;
        }
        if (it->opt_out_email != k.replaces_email) {
            if (rep) rep->superseded.push_back(k.broker_id);
            continue;
        }
        it->method        = k.method;
        it->opt_out_email = k.opt_out_email;   // empty for web, on purpose
        it->closed        = k.closed;
        if (k.closed)                    it->opt_out_url.clear();
        else if (!k.opt_out_url.empty()) it->opt_out_url = k.opt_out_url;
        if (rep) rep->applied.push_back(k.broker_id);
    }
    return out;
}

std::vector<std::string> corrections_validate(const Corrections& c) {
    std::vector<std::string> problems;
    std::set<std::string> seen;
    for (std::size_t i = 0; i < c.size(); ++i) {
        const std::string where = "correction " + std::to_string(i) +
            (c[i].broker_id.empty() ? "" : " (" + c[i].broker_id + ")");
        for (const auto& p : entry_problems(c[i])) problems.push_back(where + ": " + p);
        if (!c[i].broker_id.empty() && !seen.insert(c[i].broker_id).second)
            problems.push_back(where + ": second correction for one broker");
    }
    return problems;
}

Corrections corrections_load(const std::string& file, std::string* error) {
    if (error) error->clear();
    Corrections out;

    std::ifstream in(file);
    if (!in) return out;

    // The field reads are inside the try as well: this file is edited by hand,
    // and `value()` throws on a field of the wrong type.
    try {
        json j;
        in >> j;
        if (!j.contains("corrections") || !j["corrections"].is_array()) {
            if (error) *error = "no 'corrections' array";
            return out;
        }
        for (const auto& e : j["corrections"]) {
            Correction k;
            k.broker_id      = e.value("broker_id", "");
            k.replaces_email = e.value("replaces_email", "");
            const std::string how = e.value("method", "unknown");
            k.closed         = how == "closed";
            k.method         = method_from(how);
            k.opt_out_email  = e.value("opt_out_email", "");
            k.opt_out_url    = e.value("opt_out_url", "");
            k.basis          = basis_from(e.value("basis", "unknown"));
            k.source         = e.value("source", "");
            k.reviewed       = e.value("reviewed", "");
            k.why            = e.value("why", "");
            out.push_back(std::move(k));
        }
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return {};
    }
    return out;
}

}  // namespace delr::core
