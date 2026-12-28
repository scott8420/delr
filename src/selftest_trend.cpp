// The checks for core/Trend. Called from selftest::run().
#include "core/Intake.hpp"
#include "core/Landing.hpp"
#include "core/PageRules.hpp"
#include "core/Trend.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace delr::selftest {

using namespace delr::core;

namespace {

// Drives the real transitions and writes the rows Shell_work writes, so these
// checks measure what the app records rather than a hand-made imitation.
struct World {
    Caseload c;
    Journal  j;

    void log(Entry e) { e.seq = journal_next_seq(j); j.push_back(e); }

    Case& at(const std::string& id) {
        for (auto& k : c) if (k.id == id) return k;
        return c.front();
    }

    void add(const std::string& id, const std::string& broker, const std::string& day) {
        Case k;
        k.id = id; k.broker_id = broker; k.url = "https://example.com/" + id;
        k.first_seen = day; k.next_check = day;
        c.push_back(k);
        log(entry_opened(k, day));
    }

    void file(const std::string& id, const std::string& day) {
        Case& k = at(id);
        k = apply_filed(k, day);
        log(entry_filed(k, Method::Email, day));
    }

    // Returns the successor's id when the look found a removed listing back.
    std::string look(const std::string& id, const std::string& day, Outcome o,
                     Reason r = Reason::None) {
        Case& k = at(id);
        const Status was = k.status;
        k = apply_check(k, o, r, day, 45);
        log(entry_checked(k, day));
        const Promotion p = promotion_for(k);
        if (p == Promotion::Removed) {
            k = apply_promotion(k);
            log(entry_changed(k, was, k.status, day));
        } else if (p == Promotion::Returned) {
            std::string fresh;
            caseload_record_return(c, id, day, 45, &fresh);
            log(entry_changed(at(id), was, Status::Relisted, day, fresh));
            log(entry_opened(at(fresh), day));
            return fresh;
        }
        return {};
    }
};

bool says(const Trend& t, const std::string& what) {
    for (const auto& l : trend_details(t))
        if (l.find(what) != std::string::npos) return true;
    return false;
}

}  // namespace

void trend_checks(void (*check)(bool, const std::string&)) {
    std::printf("\n\ncore/Trend -- is the pile shrinking\n");

    {
        const Trend t = trend_for({}, {}, "2026-06-15");
        check(t.listed == 0 && t.months.empty() && t.direction == Direction::TooNew,
              "an empty caseload has no trend");
        check(trend_headline(t) == "Nothing tracked yet." && trend_details(t).empty(),
              "and says nothing is tracked rather than that nothing lists you");
    }

    {
        World w;
        w.add("a1", "a", "2026-01-10");
        w.add("a2", "a", "2026-01-10");
        w.add("b1", "b", "2026-01-10");
        w.look("a1", "2026-01-10", Outcome::Listed);
        const Trend t = trend_for(w.c, w.j, "2026-01-12");
        check(t.listed == 3 && t.sites == 2, "two listings on one broker are one site");
        check(t.seen == 1 && t.unchecked == 2,
              "a listing delr has not read counts, and is not called seen");
        check(t.direction == Direction::TooNew && says(t, "no trend to report"),
              "two days of history is not a trend");
    }

    // ── Every doubt counts as listed ────────────────────────────────────────
    {
        World w;
        w.add("a1", "a", "2026-01-10");
        w.look("a1", "2026-01-10", Outcome::Listed);
        w.look("a1", "2026-02-24", Outcome::Indeterminate, Reason::Blocked);
        Trend t = trend_for(w.c, w.j, "2026-02-24");
        check(t.listed == 1 && t.seen == 1 && t.blind == 1,
              "a wall leaves the listing counted, and says the look failed");
        check(says(t, "could not see 1 of them"), "and the page says so");

        w.look("a1", "2026-04-10", Outcome::NotFound);
        t = trend_for(w.c, w.j, "2026-04-10");
        check(t.listed == 1 && t.fading == 1 && t.down == 0,
              "one clean absence is still listed");

        w.look("a1", "2026-05-25", Outcome::NotFound);
        t = trend_for(w.c, w.j, "2026-05-25");
        check(t.listed == 0 && t.down == 1, "the second takes it out of the count");
        check(t.spans[0].gone_on == "2026-04-10" && t.spans[0].down_on == "2026-05-25",
              "first seen gone and believed gone are kept as two dates");

        w.look("a1", "2026-07-09", Outcome::Indeterminate, Reason::Timeout);
        t = trend_for(w.c, w.j, "2026-07-09");
        check(t.listed == 0 && t.down == 1 && t.blind == 0,
              "a failed recheck does not bring a removal back");
    }
    {
        Case claimed;
        claimed.id = "k1"; claimed.broker_id = "a"; claimed.url = "u";
        claimed.first_seen = "2026-01-01";
        claimed.status = Status::Removed;
        claimed.provenance = Provenance::BrokerClaim;
        Case dropped = claimed;
        dropped.id = "k2"; dropped.broker_id = "b";
        dropped.status = Status::Abandoned; dropped.provenance = Provenance::None;
        Case orphan = dropped;
        orphan.id = "k3"; orphan.broker_id = "c"; orphan.status = Status::Relisted;
        const Trend t = trend_for({claimed, dropped, orphan}, {}, "2026-03-01");
        check(t.claimed == 1 && t.down == 0, "a broker's claim is not a removal here either");
        check(t.dropped == 1, "giving up on a listing does not take it down");
        check(t.listed == 3, "a relisted case nothing carries forward still counts");
        check(t.months.back().listed == 3, "and the history agrees with all three");
    }

    {
        // Closed on two pages pasted out of a browser, no fetch by delr.
        World w;
        w.add("a1", "a", "2026-01-01");
        w.file("a1", "2026-01-02");
        for (const char* day : {"2026-01-12", "2026-01-20"}) {
            Case& k = w.at("a1");
            const Status was = k.status;
            k = apply_pasted(k, PageVerdict::Absent, day, 45);
            w.log(entry_pasted(k, day));
            for (Entry e : land_belief(w.c, "a1", was, day, 45).entries) w.log(e);
        }
        const Trend t = trend_for(w.c, w.j, "2026-03-15");
        check(t.listed == 0 && t.down == 1 && t.claimed == 0,
              "a removal read off pasted pages is down, not a claim");
        check(t.undated == 0 && t.months[0].down == 1 && t.median_days == 10,
              "with its dates, measured to the first pasted absence");
        check(t.pasted == 1 && says(t, "pages you pasted"),
              "and the page says what it rests on");
    }

    // ── Down, back, and counted once ────────────────────────────────────────
    {
        World w;
        w.add("a1", "a", "2026-01-10");
        w.look("a1", "2026-01-10", Outcome::Listed);
        w.file("a1", "2026-01-12");
        w.look("a1", "2026-02-20", Outcome::NotFound);
        w.look("a1", "2026-03-20", Outcome::NotFound);
        const std::string back = w.look("a1", "2026-05-10", Outcome::Listed);
        const Trend t = trend_for(w.c, w.j, "2026-05-15");
        check(!back.empty() && t.listed == 1 && t.sites == 1,
              "a listing that came back is one listing, not two");
        check(t.returned == 1 && t.found == 0,
              "a return is not counted as something you found");
        check(t.direction == Direction::Rising && t.listed_before == 0,
              "and it reads as rising");
        check(!says(t, "None came back"), "without blaming your own searching");
        check(t.months.size() == 5, "one row a month from the first listing on");
        if (t.months.size() == 5) {
            check(t.months[0].label == "2026-01" && t.months[0].found == 1 &&
                      t.months[0].listed == 1 && !t.months[0].partial,
                  "January: found, and up");
            check(t.months[1].listed == 1 && t.months[1].down == 0,
                  "February: missing once, still up");
            check(t.months[2].listed == 0 && t.months[2].down == 1, "March: confirmed down");
            check(t.months[3].listed == 0, "April: stays down");
            check(t.months[4].listed == 1 && t.months[4].returned == 1 && t.months[4].partial,
                  "May: back, in a month still running");
        }
        check(t.timed == 1 && t.median_days == 39,
              "the time taken runs from the request to first seen gone");
        check(t.waiting == 0, "the successor has not been asked about, so it is not waiting");
    }

    // ── Rising because you looked ───────────────────────────────────────────
    {
        World w;
        w.add("a1", "a", "2026-01-10");
        w.add("b1", "b", "2026-06-10");
        const Trend t = trend_for(w.c, w.j, "2026-06-15");
        check(t.direction == Direction::Rising && says(t, "listings you found"),
              "a rise made of finds says that is what it is");
        const Trend s = trend_for(w.c, w.j, "2026-07-10");
        check(s.direction == Direction::Steady && s.found == 0,
              "a find exactly a window ago is in the count before, not in the change");
    }

    // ── How long it takes ───────────────────────────────────────────────────
    {
        World w;
        const char* ids[] = {"a1", "b1", "c1", "d1", "e1"};
        for (const char* id : ids) w.add(id, id, "2026-01-01");
        w.look("d1", "2026-01-03", Outcome::NotFound);   // gone before the request
        for (const char* id : {"a1", "b1", "d1", "e1"}) w.file(id, "2026-01-05");
        w.look("a1", "2026-01-15", Outcome::NotFound);
        w.look("a1", "2026-01-20", Outcome::NotFound);
        // Absent, seen again, then absent for good: the run restarts.
        w.look("b1", "2026-01-10", Outcome::NotFound);
        w.look("b1", "2026-01-12", Outcome::Listed);
        w.look("b1", "2026-01-26", Outcome::NotFound);
        w.look("b1", "2026-01-28", Outcome::Indeterminate, Reason::Blocked);
        w.look("b1", "2026-02-01", Outcome::NotFound);
        w.look("c1", "2026-01-10", Outcome::NotFound);   // never asked
        w.look("c1", "2026-01-20", Outcome::NotFound);
        w.look("d1", "2026-01-20", Outcome::NotFound);
        const Trend t = trend_for(w.c, w.j, "2026-04-15");
        check(t.down == 4 && t.timed == 2,
              "only removals that followed a request are timed");
        check(t.fastest_days == 10 && t.slowest_days == 21,
              "a sighting restarts the absence and a wall does not");
        check(t.median_days == 16, "an even median rounds to the slower day");
        check(t.waiting == 1 && t.longest_wait == 100,
              "the one that never came down is printed beside the median");
        check(t.direction == Direction::Steady, "nothing moved in the last window");
        const Trend f = trend_for(w.c, w.j, "2026-02-02");
        check(f.direction == Direction::Falling && f.came_down == 4,
              "four down in a window is falling");
    }

    // ── Holes in the record ─────────────────────────────────────────────────
    {
        World w;
        w.add("a1", "a", "2026-01-01");
        w.look("a1", "2026-01-10", Outcome::NotFound);
        w.look("a1", "2026-02-10", Outcome::NotFound);
        w.add("b1", "b", "2026-01-01");
        const Trend t = trend_for(w.c, {}, "2026-03-15");
        check(t.down == 1 && t.undated == 1, "a removal with no journal row has no date");
        check(t.months.front().listed == 1 && t.months.front().found == 1,
              "so it is left out of the history whole");
        check(says(t, "no date in the history"), "and the page admits it");
    }
    {
        // The journal is written before the caseload, so a failed save leaves a
        // removal on record for a case that never got there.
        World w;
        w.add("a1", "a", "2026-01-01");
        Case ghost = w.at("a1");
        ghost.provenance = Provenance::SelfVerified;
        w.log(entry_changed(ghost, Status::Found, Status::Removed, "2026-02-01"));
        const Trend t = trend_for(w.c, w.j, "2026-03-15");
        check(t.listed == 1 && t.months.back().down == 0,
              "the case says what stands now, whatever the journal claimed");
    }
    {
        World w;
        w.add("a1", "a", "2026-05-01");
        const Trend early = trend_for(w.c, w.j, "2026-04-15");
        check(early.listed == 1 && early.months.back().listed == 1,
              "a date in the future does not split the count from its history");
        const Trend none = trend_for(w.c, w.j, "someday");
        check(none.listed == 1 && none.months.empty(),
              "no usable today: the count stands and there is no history");
        const Trend lng = trend_for(w.c, w.j, "2030-01-15");
        check(lng.months.size() == 12 && lng.months.back().label == "2030-01",
              "the table keeps the most recent year");
    }

    // ── The figures have to add up, every day ───────────────────────────────
    {
        World w;
        w.add("a1", "a", "2026-01-31");
        w.add("b1", "b", "2026-02-28");
        w.add("c1", "a", "2026-03-31");
        w.look("a1", "2026-03-01", Outcome::NotFound);
        w.look("a1", "2026-03-31", Outcome::NotFound);
        w.look("b1", "2026-04-01", Outcome::NotFound);
        w.look("b1", "2026-04-30", Outcome::NotFound);
        w.look("a1", "2026-05-01", Outcome::Listed);

        const Trend t = trend_for(w.c, w.j, "2026-06-10");
        bool rolls = true;
        int prev = 0;
        for (const auto& m : t.months) {
            if (m.listed != prev + m.found + m.returned - m.down) rolls = false;
            if (m.sites > m.listed) rolls = false;
            prev = m.listed;
        }
        check(rolls, "each month is the one before, plus arrivals, less removals");
        check(!t.months.empty() && t.months.back().listed == t.listed &&
                  t.months.back().sites == t.sites,
              "and the last row equals the headline");
        check(t.listed == t.listed_before + t.found + t.returned - t.came_down,
              "and so does the window");
    }

    // ── Nothing personal in what it prints ──────────────────────────────────
    {
        World w;
        w.add("a1", "a", "2026-01-01");
        w.at("a1").url  = "https://example.com/Jane-Roe/TN";
        w.at("a1").note = "Jane-Roe";
        const Trend t = trend_for(w.c, w.j, "2026-03-01");
        std::string all = trend_headline(t);
        for (const auto& l : trend_details(t)) all += l;
        for (const auto& s : t.spans) all += span_text(s);
        check(all.find("Jane") == std::string::npos, "no url and no note in any sentence");
    }
}

}  // namespace delr::selftest
