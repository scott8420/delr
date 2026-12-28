#include "net/Check.hpp"

#include "net/Observer.hpp"

namespace delr::net {

CheckResult run_check(const std::string& url, const core::EgressPolicy& policy,
                      const core::PageRule* rule, const core::PageNeedles& needles,
                      std::int64_t now_s) {
    CheckResult out;
    const core::EgressObservation obs =
        preflight(policy, observer_config(policy), now_s);
    out.verdict = core::egress_check(policy, obs, now_s);

    FetchRequest req;
    req.url = url;
    const FetchResult r = fetch(req, policy, obs, now_s);
    out.error = r.error;
    out.ms    = r.elapsed_ms;

    // A refusal carries the verdict that caused it, which may be sharper than
    // the preflight's from a moment earlier: the tunnel can drop in between.
    if (r.error == FetchError::Refused) out.verdict = r.verdict;

    out.ours = !fetch_ok(r) && fetch_error_is_ours(r.error);
    if (!out.ours) out.page = core::page_check(rule, r.status, r.body, needles);
    return out;
}

}  // namespace delr::net
