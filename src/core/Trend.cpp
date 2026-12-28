#include "core/Trend.hpp"

#include <algorithm>
#include <cstdio>
#include <set>

namespace delr::core {

const char* footing_name(Footing f) {
    switch (f) {
        case Footing::Seen:      return "seen";
        case Footing::Unchecked: return "unchecked";
        case Footing::Fading:    return "fading";
        case Footing::Claimed:   return "claimed";
        case Footing::Dropped:   return "dropped";
        case Footing::Down:      return "down";
        case Footing::Replaced:  return "replaced";
    }
    return "unchecked";
}

bool footing_is_listed(Footing f) {
    return f != Footing::Down && f != Footing::Replaced;
}

const char* direction_name(Direction d) {
    switch (d) {
        case Direction::TooNew:  return "too-new";
        case Direction::Falling: return "falling";
        case Direction::Steady:  return "steady";
        case Direction::Rising:  return "rising";
    }
    return "too-new";
}

namespace {

// Nothing happened tomorrow. A clock that ran ahead and was corrected leaves
// dates past today, and an unclamped one would make the last month disagree
// with the count printed above it.
std::string clamp(const std::string& iso, const std::string& today) {
    if (!date_valid(iso)) return {};
    return date_valid(today) && date_compare(iso, today) > 0 ? today : iso;
}

const Case* successor_of(const Caseload& c, const std::string& id) {
    for (const auto& k : c)
        if (!k.supersedes.empty() && k.supersedes == id) return &k;
    return nullptr;
}

// Did delr itself read the record as gone. A pasted page counts: the judgment
// was delr's and only the delivery was yours. A letter does not.
bool delr_read_it(Provenance p) {
    return p == Provenance::SelfVerified || p == Provenance::PagePasted;
}

// The row that says delr read this listing as gone, as an index into the
// case's entries, or -1. The LAST such row: the journal is written before the
// caseload, so a failed save leaves a removal on record that the case never
// reached, followed later by the real one.
int removal_row(const std::vector<const Entry*>& rows) {
    for (int i = static_cast<int>(rows.size()) - 1; i >= 0; --i) {
        const Entry& e = *rows[static_cast<std::size_t>(i)];
        if (e.kind == Kind::Changed && e.to == Status::Removed &&
            delr_read_it(e.provenance) && date_valid(e.date))
            return i;
    }
    return -1;
}

// Walk back from the removal through clean absences. A look that could not see
// neither extends the run nor breaks it; a sighting ends it.
std::string first_absence(const std::vector<const Entry*>& rows, int removal) {
    std::string start = rows[static_cast<std::size_t>(removal)]->date;
    for (int i = removal - 1; i >= 0; --i) {
        const Entry& e = *rows[static_cast<std::size_t>(i)];
        if (e.kind != Kind::Checked && e.kind != Kind::Pasted) continue;
        if (e.outcome == Outcome::Listed) break;
        if (e.outcome == Outcome::NotFound && date_valid(e.date)) start = e.date;
    }
    return start;
}

Footing footing_for(const Case& k, bool has_successor) {
    switch (k.status) {
        case Status::Relisted:
            return has_successor ? Footing::Replaced : Footing::Seen;
        case Status::Abandoned:
            return Footing::Dropped;
        case Status::Removed:
            return delr_read_it(k.provenance) ? Footing::Down : Footing::Claimed;
        default:
            break;
    }
    if (k.clean_absences > 0) return Footing::Fading;
    // `last_verified` moves on a clean look and on nothing else, and with no
    // absence standing the last clean look was a sighting.
    if (date_valid(k.last_verified)) return Footing::Seen;
    return Footing::Unchecked;
}

Span span_for(const Case& k, const Caseload& c, const Journal& j,
              const std::string& today) {
    Span s;
    s.case_id   = k.id;
    s.broker_id = k.broker_id;
    s.returned  = !k.supersedes.empty();
    s.blind     = k.outcome == Outcome::Indeterminate;

    const Case* next = successor_of(c, k.id);
    s.footing = footing_for(k, next != nullptr);

    s.pasted  = s.footing == Footing::Down && k.provenance == Provenance::PagePasted;

    const auto rows = journal_for_case(j, k.id);

    s.found_on = clamp(k.first_seen, today);
    if (s.found_on.empty())
        if (const Entry* e = journal_first(j, k.id, Kind::Opened))
            s.found_on = clamp(e->date, today);

    s.filed_on = clamp(journal_filed_on(j, k.id), today);
    if (s.filed_on.empty()) s.filed_on = clamp(k.requested, today);

    // The case is authoritative about the present, so a removal row counts
    // only for a case that says it got there.
    if (s.footing == Footing::Down || s.footing == Footing::Replaced) {
        const int at = removal_row(rows);
        if (at >= 0) {
            s.down_on = clamp(rows[static_cast<std::size_t>(at)]->date, today);
            s.gone_on = clamp(first_absence(rows, at), today);
        } else if (s.footing == Footing::Down) {
            s.undated = true;
        }
        if (next) s.replaced_on = clamp(next->first_seen, today);
    }

    if (!s.filed_on.empty()) {
        if (!s.gone_on.empty()) {
            const int d = date_days_between(s.filed_on, s.gone_on);
            if (d >= 0) s.days_to_down = d;   // negative: gone before we asked
        } else if (footing_is_listed(s.footing) && date_valid(today)) {
            s.days_waiting = date_days_between(s.filed_on, today);
        }
    }
    return s;
}

// The day it left the count, or empty.
const std::string& closed_on(const Span& s) {
    return s.down_on.empty() ? s.replaced_on : s.down_on;
}

// Was this listing up at the end of `day`? One with no usable start date
// counts as up all along, which is the direction every doubt here falls.
bool up_at(const Span& s, const std::string& day) {
    if (s.undated) return false;
    if (!s.found_on.empty() && date_compare(s.found_on, day) > 0) return false;
    if (footing_is_listed(s.footing)) return true;
    const std::string& end = closed_on(s);
    // Replaced on a date nobody can read: the successor has no readable start
    // either, so it already counts for the whole of history.
    if (end.empty()) return false;
    return date_compare(end, day) > 0;
}

int listed_at(const std::vector<Span>& spans, const std::string& day,
              int* sites = nullptr) {
    int n = 0;
    std::set<std::string> who;
    for (const auto& s : spans)
        if (up_at(s, day)) { ++n; who.insert(s.broker_id); }
    if (sites) *sites = static_cast<int>(who.size());
    return n;
}

// Events with from < date <= to.
void flows(const std::vector<Span>& spans, const std::string& from,
           const std::string& to, int& found, int& returned, int& down) {
    const auto in = [&](const std::string& d) {
        return !d.empty() && date_compare(d, from) > 0 && date_compare(d, to) <= 0;
    };
    for (const auto& s : spans) {
        // An undated removal is out of the history whole. Counting its arrival
        // and never its departure would leave the columns not adding up.
        if (s.undated) continue;
        if (in(s.found_on)) ++(s.returned ? returned : found);
        if (in(s.down_on)) ++down;
    }
}

std::string month_first(int ym) {   // ym = year * 12 + month - 1
    char buf[32];
    std::snprintf(buf, sizeof buf, "%04d-%02d-01", ym / 12, ym % 12 + 1);
    return buf;
}

int month_index(const std::string& iso) {
    return std::stoi(iso.substr(0, 4)) * 12 + std::stoi(iso.substr(5, 2)) - 1;
}

std::string count(int n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

std::string days(int n) { return count(n, "day", "days"); }

}  // namespace

Trend trend_for(const Caseload& c, const Journal& j, const std::string& today,
                int max_months) {
    Trend t;
    t.spans.reserve(c.size());

    std::set<std::string> who;
    std::vector<int> took;
    std::string earliest;

    for (const auto& k : c) {
        Span s = span_for(k, c, j, today);
        switch (s.footing) {
            case Footing::Seen:      ++t.seen;      break;
            case Footing::Unchecked: ++t.unchecked; break;
            case Footing::Fading:    ++t.fading;    break;
            case Footing::Claimed:   ++t.claimed;   break;
            case Footing::Dropped:   ++t.dropped;   break;
            case Footing::Down:      ++t.down;      break;
            case Footing::Replaced:                 break;
        }
        if (footing_is_listed(s.footing)) {
            ++t.listed;
            who.insert(s.broker_id);
            if (s.blind) ++t.blind;
        }
        if (s.undated) ++t.undated;
        if (s.pasted) ++t.pasted;
        if (s.days_to_down >= 0) took.push_back(s.days_to_down);
        if (s.days_waiting >= 0) {
            ++t.waiting;
            t.longest_wait = std::max(t.longest_wait, s.days_waiting);
        }
        if (!s.undated && !s.found_on.empty() &&
            (earliest.empty() || date_compare(s.found_on, earliest) < 0))
            earliest = s.found_on;
        t.spans.push_back(std::move(s));
    }
    t.sites = static_cast<int>(who.size());

    if (!took.empty()) {
        std::sort(took.begin(), took.end());
        const std::size_t n = took.size();
        t.timed        = static_cast<int>(n);
        t.fastest_days = took.front();
        t.slowest_days = took.back();
        // An even count rounds up: the slower reading, like every other doubt.
        t.median_days  = n % 2 ? took[n / 2]
                               : (took[n / 2 - 1] + took[n / 2] + 1) / 2;
    }

    if (!date_valid(today) || earliest.empty()) return t;

    const std::string before = date_add_days(today, -t.window_days);
    flows(t.spans, before, today, t.found, t.returned, t.came_down);
    t.listed_before = listed_at(t.spans, before);
    // With no record that old, "0 before" would mean "we were not looking" and
    // every first month would read as an attack.
    if (date_compare(earliest, before) <= 0)
        t.direction = t.listed < t.listed_before ? Direction::Falling
                    : t.listed > t.listed_before ? Direction::Rising
                                                 : Direction::Steady;

    const int last  = month_index(today);
    const int first = std::max(month_index(earliest), last - std::max(max_months, 1) + 1);
    for (int ym = first; ym <= last; ++ym) {
        const std::string start = month_first(ym);
        const std::string end   = date_add_days(month_first(ym + 1), -1);
        Month m;
        m.label   = start.substr(0, 7);
        m.partial = date_compare(end, today) > 0;
        const std::string upto = m.partial ? today : end;
        m.listed  = listed_at(t.spans, upto, &m.sites);
        flows(t.spans, date_add_days(start, -1), upto, m.found, m.returned, m.down);
        t.months.push_back(std::move(m));
    }
    return t;
}

// ── Saying it ────────────────────────────────────────────────────────────────

std::string trend_headline(const Trend& t) {
    if (t.spans.empty()) return "Nothing tracked yet.";
    if (t.listed == 0)
        return "None of the listings you are tracking is still up, as far as "
               "delr's own checks can tell.";
    return count(t.sites, "site lists", "sites list") + " you (" +
           count(t.listed, "listing", "listings") + ").";
}

std::vector<std::string> trend_details(const Trend& t) {
    std::vector<std::string> out;
    if (t.spans.empty()) return out;

    // What the count rests on. Silent when all of it is plain sightings.
    if (t.listed > t.seen) {
        std::string line = "Of those: " + std::to_string(t.seen) + " seen by delr";
        if (t.unchecked)
            line += ", " + std::to_string(t.unchecked) + " found by you and not read yet";
        if (t.fading)
            line += ", " + std::to_string(t.fading) +
                    " missing on the last clean look and waiting for a second";
        if (t.claimed)
            line += ", " + std::to_string(t.claimed) + " only claimed to be gone";
        if (t.dropped)
            line += ", " + std::to_string(t.dropped) + " you stopped chasing";
        out.push_back(line + ".");
    }
    if (t.blind)
        out.push_back("The last check could not see " +
                      count(t.blind, "of them. It counts", "of them. They count") +
                      " as listed until one can.");

    const std::string window = "the last " + days(t.window_days);
    std::string change;
    switch (t.direction) {
        case Direction::TooNew:
            change = "Less than " + days(t.window_days) +
                     " of history, so there is no trend to report yet.";
            break;
        case Direction::Falling:
            change = "Falling: " + std::to_string(t.listed_before) + " listed " +
                     days(t.window_days) + " ago, " + std::to_string(t.listed) + " now.";
            break;
        case Direction::Steady:
            change = "Steady: " + std::to_string(t.listed) + " listed, the same as " +
                     days(t.window_days) + " ago.";
            break;
        case Direction::Rising:
            change = "Rising: " + std::to_string(t.listed_before) + " listed " +
                     days(t.window_days) + " ago, " + std::to_string(t.listed) + " now.";
            // The one misreading worth heading off: looking harder is not
            // being listed more.
            if (t.returned == 0 && t.found > 0)
                change += " None came back; the rise is listings you found.";
            break;
    }
    out.push_back(change);
    out.push_back("In " + window + ": " + std::to_string(t.found) + " newly found, " +
                  std::to_string(t.returned) + " came back, " +
                  std::to_string(t.came_down) + " confirmed down.");

    if (t.timed == 1)
        out.push_back("Time to come down: the one removal that followed a request "
                      "was first seen gone after " + days(t.median_days) + ".");
    else if (t.timed > 1)
        out.push_back("Time to come down: " + days(t.median_days) +
                      " from request to first seen gone (median of " +
                      std::to_string(t.timed) + "; fastest " +
                      std::to_string(t.fastest_days) + ", slowest " +
                      std::to_string(t.slowest_days) + ").");
    if (t.waiting)
        out.push_back(std::to_string(t.waiting) +
                      " asked and still counted as up, the longest for " +
                      days(t.longest_wait) + ".");
    if (t.pasted)
        out.push_back(count(t.pasted, "removal rests", "removals rest") +
                      " partly on pages you pasted, not only on delr's own fetches.");
    if (t.undated)
        out.push_back(count(t.undated, "removal has", "removals have") +
                      " no date in the history, so the figures over time leave " +
                      (t.undated == 1 ? "it" : "them") + " out.");
    return out;
}

std::string span_text(const Span& s) {
    std::string line;
    switch (s.footing) {
        case Footing::Seen:      line = "listed"; break;
        case Footing::Unchecked: line = "listed, by your own look; delr has not read it yet"; break;
        case Footing::Fading:    line = "missing on the last clean look; one more to be sure"; break;
        case Footing::Claimed:   line = "said to be gone; delr has not seen that"; break;
        case Footing::Dropped:   line = "you stopped chasing it; not seen gone"; break;
        case Footing::Down:      line = s.pasted ? "down, going partly by pages you pasted" : "down"; break;
        case Footing::Replaced:  line = "came back, and is tracked again as a new case"; break;
    }
    if (!s.gone_on.empty())  line += ", first seen gone " + s.gone_on;
    if (s.undated)           line += ", date not recorded";
    if (s.days_to_down >= 0) line += ", " + days(s.days_to_down) + " after the request";
    if (s.days_waiting >= 0) line += ", asked " + days(s.days_waiting) + " ago";
    if (s.returned)          line += ", had come down before";
    if (s.blind)             line += " (the last check could not see the page)";
    if (!s.found_on.empty()) line += ".  Found " + s.found_on + ".";
    else                     line += ".";
    return line;
}

}  // namespace delr::core
