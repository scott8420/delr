#pragma once
#include <cstdint>
#include <string>

#include "core/Egress.hpp"
#include "core/PageRules.hpp"
#include "net/Fetch.hpp"

// One check, from preflight to verdict, for whoever is asking: the window's
// worker thread or `--run-due`. Blocks for two or three round trips.
//
// The page is read inside this call and dropped. What comes back is a verdict,
// so the broker's text about the user never reaches a caller that could keep it.
namespace delr::net {

struct CheckResult {
    core::Verdict     verdict = core::Verdict::Unconfigured;
    FetchError        error   = FetchError::NotBuilt;
    // Nothing reached the broker. Pessimistic until judged.
    bool              ours    = true;
    core::PageVerdict page    = core::PageVerdict::NoResponse;
    long              ms      = 0;
};

// `rule` may be null: the page is fetched and comes back unreadable.
CheckResult run_check(const std::string& url, const core::EgressPolicy& policy,
                      const core::PageRule* rule, const core::PageNeedles& needles,
                      std::int64_t now_s);

}  // namespace delr::net
