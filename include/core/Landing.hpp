#pragma once
#include <string>
#include <vector>

#include "core/Case.hpp"
#include "core/Journal.hpp"
#include "core/PageRules.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Landing -- what a finished check does to the caseload and the history.
//
// Lifted out of the window when a second caller arrived: `delr --run-due` runs
// the same check with no display. Two copies of "two clean absences means
// removed, and write both down" would drift, and the one nobody watches is the
// one that would be wrong.
//
// Pure. It changes the caseload it is handed and returns the entries to write,
// in order. The caller owns both files.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr::core {

struct Landing {
    bool found = false;   // false: the case is gone, and nothing was changed

    // What was SEEN comes first and what was BELIEVED because of it after, as
    // separate rows, so the history can show the two clean absences and the
    // removal they led to rather than only the conclusion.
    std::vector<Entry> entries;

    Promotion   promotion = Promotion::None;
    std::string successor_id;   // set when a listing came back
};

// `ours`: nothing reached the broker (our tunnel, our proxy, our build), so
// this is recorded as declined and `page` is ignored. Otherwise `page` is what
// the fetch showed, a wall included: a wall is something the broker did.
Landing land_check(Caseload& c, const std::string& case_id, bool ours,
                   PageVerdict page, const std::string& today, int recheck_days,
                   bool unattended);

}  // namespace delr::core
