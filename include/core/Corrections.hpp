#pragma once
#include "core/Broker.hpp"

#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Corrections -- where the registry is wrong about how to reach somebody.
//
// The registry is what a company FILED, once, for a regulator. It is complete
// and it is not always right: a legal department's mailbox that turns removal
// requests away, or an address the company's own policy never offers for them.
// A request sent there starts a clock against nobody.
//
// ── Why this is not an edit to brokers.json ──────────────────────────────────
// Because the edit would not survive. `roster_merge` takes the email, the
// rights URL and the method from the incoming registry on every import, and it
// is right to: those are the registry's facts. So a hand-fixed address in the
// roster lasts until the next annual file and then quietly reverts.
//
// It must not be baked in either. `roster_merge` tells sibling registrants
// apart by name plus the address they FILED, so a corrected address saved into
// the roster would stop matching its own row. Hence an overlay: the roster on
// disk stays exactly what was filed, and this is laid over it in memory, after
// every load.
//
// ── A correction expires when the filing changes ─────────────────────────────
// Each one names the filed address it was written against (`replaces_email`).
// When a later import brings a different one, the company has refiled, the
// premise is gone, and the correction is NOT applied -- it is reported, for a
// human to look at again. Overriding a fresh filing with an old note would be
// this file committing the error it exists to fix.
//
// GTK-free. The caller resolves the path. No PII: public facts about companies.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr::core {

// Who says so. A field and not a footnote, for the same reason a case records
// who says a listing is gone: the two are different weights of evidence.
enum class Basis {
    Company,    // read on the company's own page
    Reported,   // somebody else says so; the company's page was not read
    Unknown
};

const char* basis_name(Basis b);
Basis       basis_from(const std::string& s);

// The whole channel, not a patch to part of it. A `web` correction leaves the
// broker with NO email, because `compose_channel` falls back to whatever
// address is on hand and the filed one is the thing being withdrawn.
struct Correction {
    std::string broker_id;        // -> Broker::id
    std::string replaces_email;   // the filed address this was written against

    // The company has shut down: "method": "closed" in the file. Withdraws every
    // channel. It expires like any other correction, so a company that files a
    // new address is back in business as far as delr is concerned.
    bool        closed = false;

    Method      method = Method::Unknown;   // Web or Email; unused when closed
    std::string opt_out_email;    // for Email
    std::string opt_out_url;      // for Web; for Email, empty keeps the roster's

    Basis       basis = Basis::Unknown;
    std::string source;           // the page it was read on
    std::string reviewed;         // ISO date somebody read it
    std::string why;              // one sentence
};

using Corrections = std::vector<Correction>;

struct CorrectionReport {
    std::vector<std::string> applied;      // broker ids
    std::vector<std::string> superseded;   // ids whose filed address has moved on
    std::vector<std::string> unknown;      // ids the roster does not hold
};

// Pure: the roster in, the corrected roster out. Never save the result over
// the roster file -- see the header.
Roster corrections_apply(const Roster& r, const Corrections& c,
                         CorrectionReport* rep = nullptr);

// One sentence per problem; empty means clean. An entry that fails this is not
// applied by `corrections_apply` either, so a malformed one cannot leave a
// broker with nowhere to write.
std::vector<std::string> corrections_validate(const Corrections& c);

// First-run tolerant: a missing file is an empty table, and the roster is then
// used as filed. There is no save -- nothing in the program writes this file.
Corrections corrections_load(const std::string& file, std::string* error = nullptr);

}  // namespace delr::core
