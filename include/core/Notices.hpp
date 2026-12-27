#pragma once
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Notices -- who else's work is in this binary, and what they ask in return.
//
// A table and not a paragraph, for the same reason `core/Guide` is: a paragraph
// in a window is unreachable to every check in this program, and the failure
// mode here is silent and legal rather than cosmetic. Somebody adds a library,
// the build goes green, the About window still lists six things, and the
// distribution is now out of compliance with a licence nobody re-read.
//
// WHAT THE LICENCES ACTUALLY ASK
// -------------------------------
// Two different obligations are in play and the table keeps them apart, because
// conflating them is how projects get this wrong:
//
//   VENDORED -- the source is IN this repository. MIT and BSD-style licences
//   require the copyright notice and the permission notice to travel with the
//   code. `third_party/nlohmann/json.hpp` carries its own header, which
//   satisfies the source distribution; this table is what satisfies the BINARY
//   one. If delr ever ships a compiled artefact, this window is the notice.
//
//   LINKED -- the library is the user's, installed by their distribution. LGPL
//   (GTK, gtkmm) is satisfied for a dynamically-linked build by the user's
//   ability to replace the library, which they have; attribution is still owed
//   and still cheap.
//
// DATA is a third row and not a licence at all. delr ships a public-record CSV,
// and provenance for evidence is a habit this program already has everywhere
// else -- `Provenance` is a field on a case for exactly this reason. A table of
// 544 companies that does not say where it came from is the same defect as a
// verdict that does not say who observed it.
//
// NOT LEGAL ADVICE, and this header is not the place it would come from. What
// the table guarantees is that the facts are stated, versioned with the repo,
// and impossible to leave blank without failing a check. Whether the set is
// COMPLETE is a judgement only a person can make, which is why the checks
// assert a count -- adding a dependency should break the build until somebody
// has looked at this file.
// ─────────────────────────────────────────────────────────────────────────────
namespace delr::core {

// How the work got here. Decides what is owed, so it is a field rather than
// prose in the note.
enum class Bond {
    Linked,    // the user's copy, found at build time and dynamically linked
    Vendored,  // the source is in this repository
    Data       // shipped content, not code
};

struct Notice {
    std::string name;
    std::string license;    // SPDX identifier where one exists
    std::string copyright;  // the line the licence requires be reproduced
    std::string url;
    Bond        bond;
    // Why it is here, in the user's terms. An attribution list that only names
    // licences tells a reader nothing about what their machine is running.
    std::string note;
};

// The table. Pure -- reads no file, no clock, and takes no argument, so like
// `guide_for` there is no route by which anything about the user reaches it.
std::vector<Notice> notices();

const char* bond_name(Bond b);

// The version of the one VENDORED library, reported by the code that actually
// includes it.
//
// Here rather than in the About window because `third_party/` is private to
// delr_core -- by design, so a stray UI include cannot quietly make the core
// depend on something. The window asking the core for this is the seam working
// rather than a detour around it, and it means the number cannot be a
// hardcoded string that goes stale on the next vendor bump.
std::string vendored_json_version();

// The same table as plain text, for `delr --notices`.
//
// A second renderer on purpose: the About window needs a display and this
// program's whole discipline is that a claim with only one channel of evidence
// is not verified. This one can be read over a pipe, diffed in a review, and
// checked by somebody who is not running a desktop -- which includes every
// session that built this file.
std::string notices_text();

}  // namespace delr::core
