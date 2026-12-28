# delr

A local-first tool for getting your personal data out of data brokers, and —
more to the point — for checking that it *stays* out.

Built on the disciplines in the working rules and CANON (kept in a separate
docs repo, deliberately not vendored here) and the Cairn seed: a GTK-free
core with the seam enforced by the build graph, a split-class Shell, a
mandatory-name widget substrate, and a headless selftest that has to pass
before anything ships.

## Why this exists

Commercial removal services sell clerical persistence, not technology. Strip
one down and it's three tables: **brokers** (who holds data and how they let
you out), **cases** (what you've asked, when, and where it stands), and your
**profile** (the identifiers a request is made against). Everything else is a
view over those.

Except one thing, and it's the thing they don't keep: a **journal**. A case
holds the *last* check and every new one overwrites it, which is a snapshot
wearing a record's clothes. Ask a removal service how many times it looked, or
how long a broker has been refusing you, and it has no answer because it never
wrote one down. `journal.ndjson` -- under your state directory, append-only,
one line per act, never rewritten -- is where delr writes it down.

The part nobody does is verification. A removal service reports its own
success; California's DROP platform reports what the broker self-declares.
Neither goes back to look at the live page in ninety days, and re-listing is
routine. That gap is the reason for this app.

## The division of labour

**Discovery is yours.** You find your own listing, in your own browser, with
your own fingers. Broker sites sit behind CAPTCHAs and bot defences, every
scraper needs its own parser, and every parser breaks on their schedule — and
querying a broker for yourself can be a signal to them rather than an
observation of them.

**The first request is yours to send.** delr drafts it -- the right law, the
listing, the minimum it can say and still be acted on -- and nothing goes until
you have read it. Copy it into your own mail, or set up a mailbox and press Send.
That first email gives a company your name and an address, which can't be taken
back, so no setting lets delr send one by itself.

**Verification is the machine's.** Once a listing URL is known, checking
whether it's still live is cheap, robust, and needs doing every 45 days
forever. That's the job a computer should have.

**The request says as little as it can.** Every other path in delr moves
information toward you. Filing is the one that moves information *away*, to a
company whose business is collecting it -- so the default request carries the
listing URL, the name printed on that listing, and an address to reply to, and
nothing else. The first two are the broker's own page handed back to them. Your
other names, phone numbers, and cities are each an explicit tick, because each
one is a fact they did not have before you asked them to hold less.

**What you can demand depends on where you live.** Most US states grant no
deletion right at all. Where delr has the law on file it names it and states
the deadline; where it does not, the request asks under the broker's own posted
policy and says so. Some laws cover only what you gave a company yourself, and
then the request says which part rests on the law. It will not cite a statute you cannot invoke -- a bluff is
checkable in thirty seconds by the desk that reads it.

**Your profile is a search key, not a submission.** delr needs to know what a
listing about you would print -- names you've gone by, places you've lived,
numbers, handles -- because a broker's page is only evidence about *you* if your
own details are on it. Those terms are kept on your machine, mode 0600, and
typing them sends nothing anywhere. Old details matter most: a broker's record is
a decade of accretion, and the address from three moves ago is often the one that
finds you. delr asks for a birth *year* and not a date of birth, because a year
disambiguates you from the other person with your name and that is the whole job.

**delr can act on its own, if you say so.** By default it starts nothing by
itself. "What delr may do" in the menu lets it recheck your listings as they
come due, for a day, a week, 30 days, or until you turn it off; when the time
runs out it goes back to waiting for you. It works while delr is open, or on a
timer with `--run-due` (below), uses the
same tunnel gate as the button, skips pages it has no rule to read, and marks
each check it started in the history.

**delr can send email from a mailbox made for it.** "Mailbox" in the menu takes an
address, its server, and an app password, which goes into your desktop's keyring
and never into delr's files. Use a free mailbox made only for this, or an alias such
as an iCloud one: put the alias as the address and your main address as the
sign-in. delr gives the sign-in to the mail server only, never to a company. With
it, you
can send requests from the request window, and let delr send a follow-up when a
company misses its legal deadline: once per deadline, only where delr sent the
first request, and at most ten a day. Mail goes through the same tunnel gate as
everything else. delr can't read replies, so record them, or it may chase a
company that has answered. The history keeps the date, the case, the company and
whether your provider accepted the message, never an address or the text.

**Some sites refuse every program.** For those, open the listing in your own
browser, copy the page, and use "Check a pasted page". delr reads it with the
same rule it would use on a page it fetched, but it cannot see where the page
came from, so a pasted look counts for less: only the site's own "nothing here"
wording counts as gone, two pastes in a day are one look, and a broker's claim
never stands in for one of the two looks a removal needs. A case closed this way
is marked `page-pasted`, never `self-verified`.

## Build

```
./setup-dev.sh     # Debian/Ubuntu dev packages (one time)
./build.sh         # configure + build
./run.sh           # build, then start the app
./build/delr --selftest    # the core's checks, on demand
./build/delr --netcheck                                # preflight the saved policy
./build/delr --netcheck wg0 socks5h://127.0.0.1:1080   # or an ad-hoc one
./build/delr --run-due     # one due follow-up or recheck, if you have allowed it
./build/delr --import-registry data/registry/cppa_registry2026.csv   # rebuild the roster
```

`--netcheck` runs the whole preflight -- against the saved policy when given no
arguments, or a named interface when given one -- and reports what it found
**without printing a single address** -- not the exit, not the tunnel's
own, not the resolver. It is the thing to paste into a bug report when a check
will not run.

`--run-due` sends one follow-up that is owed, or rechecks one due listing, with
no window, and exits. It does nothing unless you have allowed it in the app, and nothing while the app is open.
To have it run on a timer, from the folder you cloned delr into:

```
mkdir -p ~/.config/systemd/user
cat > ~/.config/systemd/user/delr-due.service <<EOF
[Service]
Type=oneshot
WorkingDirectory=$PWD
ExecStart=$PWD/build/delr --run-due
EOF
cat > ~/.config/systemd/user/delr-due.timer <<EOF
[Timer]
OnBootSec=10min
OnUnitActiveSec=15min
[Install]
WantedBy=timers.target
EOF
systemctl --user daemon-reload
systemctl --user enable --now delr-due.timer
```

It runs while you are logged in. `systemctl --user disable --now delr-due.timer`
stops it, and so does turning the permission off in the app.

`--import-registry` rebuilds `data/brokers.json` from California's data broker
registry export. **You do not have to trust the roster shipped here** -- download
the state's CSV yourself and run the command; the transformation is in the tree,
it is checked, and it merges rather than overwrites, so anything you have added
or annotated survives.

Some filed addresses are the wrong place to ask. `data/corrections.json` holds
the right ones, each with the page it was read on, and is laid over the roster
when it loads. A company that has shut down is marked closed there. It is a separate file because an import takes contact details
from the registry and would undo a fix made in `brokers.json`. The import
reports any correction whose filed address has since changed.

One binary. The core's checks ride in it behind `--selftest` rather than a
second executable; they run when you ask for them, not as part of the build.

gtkmm is **optional at configure time**: without it you still get `delr_core`,
so the library builds anywhere, but the app and its checks need the full stack.

## Status

Stub. What exists and is exercised:

| Piece | Where | State |
|---|---|---|
| Broker roster + JSON pump + validation | `include/core/Broker.hpp`, `src/core/Broker.cpp` | exercised |
| Registry importer: CSV -> roster, merged not overwritten | `include/core/RosterImport.hpp`, `src/core/RosterImport.cpp` | exercised; **724 brokers, 914 listing domains** |
| Caseload: status/outcome/provenance, dates, scheduling, exposure roll-up | `include/core/Case.hpp`, `src/core/Case.cpp` | exercised |
| Trend: sites listing you, new and returned, time to come down, month by month | `include/core/Trend.hpp`, `src/core/Trend.cpp` | exercised |
| Promotion: when a listing is believed gone, and when it has come back | `include/core/Case.hpp`, `src/core/Case.cpp` | exercised |
| Intake: URL parse, broker match by host, id minting, duplicate + relist detection | `include/core/Intake.hpp`, `src/core/Intake.cpp` | exercised |
| Egress policy: bind, preflight identity, DNS mode, one named verdict | `include/core/Egress.hpp`, `src/core/Egress.cpp` | exercised |
| A DNS mode an ordinary VPN account can meet, with the leak test as its guarantee | `include/core/Egress.hpp`, `src/core/Probe.cpp` | exercised |
| Page rules: what a fetched page has to say for a listing to count as gone | `include/core/PageRules.hpp`, `src/core/PageRules.cpp` | exercised |
| Teaching a page rule: two captured pages, judged phrases, the rule run as it is written | `include/core/Teach.hpp`, `src/core/Teach.cpp` | exercised |
| The refusal that keeps a shareable rules file free of you | `src/core/Teach.cpp` | exercised |
| Profile: the terms a listing about you would print, and the needles derived from them | `include/core/Profile.hpp`, `src/core/Profile.cpp` | exercised |
| The observer's judgment: readings -> observation | `include/core/Probe.hpp`, `src/core/Probe.cpp` | exercised |
| The verification fetch, over libcurl, gated by the policy | `include/net/Fetch.hpp`, `src/net/Fetch.cpp` | exercised; fetches real pages |
| The syscall shim: getifaddrs, bind, routes, echo, canary | `include/net/Observer.hpp`, `src/net/Observer.cpp` | exercised; runs a real preflight |
| Egress policy on disk, 0600 because it holds your own address | `src/core/Egress.cpp` | exercised; round-trips |
| Recording your no-tunnel baseline -- your own address AND who answers your lookups | `src/net/Observer.cpp` | exercised (its refusals); one real request |
| Page rules loaded and validated against the roster -- shipped merged with authored | `src/Shell_handlers.cpp` | exercised |
| The teaching window: paste a page, click phrases, watch the rule work | `include/TeachDialog.hpp`, `src/TeachDialog.cpp` | compiles; **unverified visually** |
| Checking a page you pasted, for sites that refuse the fetch | `include/PasteDialog.hpp`, `src/PasteDialog.cpp`, `src/core/PageRules.cpp` | exercised |
| The check, wired to a button: preflight, fetch, read the page, record it | `src/Shell_work.cpp` | compiles; **unverified visually** |
| The maintenance queue -- listings fetched and not readable | `src/Shell_handlers.cpp` | compiles; **unverified visually** |
| Follows the desktop light/dark preference | `include/Appearance.hpp`, `src/Appearance.cpp` | working |
| Core checks (`delr --selftest`) | `src/selftest.cpp` | 1352 pass / 0 fail, run on demand |
| What delr may do on its own, with an end date | `include/core/Allowance.hpp`, `src/core/Allowance.cpp` | exercised |
| Email from delr's own mailbox, and follow-ups when a deadline is missed | `src/core/Mail.cpp`, `src/net/Mail.cpp`, `src/MailDialog.cpp` | exercised, against a local mail server |
| One due recheck with no window (`delr --run-due`) | `src/rundue.cpp`, `src/core/Landing.cpp` | exercised, against a local stand-in for a broker |
| One real preflight, printing no addresses (`delr --netcheck [wg0]`) | `src/netcheck.cpp` | works, against the saved policy or an ad-hoc one |
| Tunnel settings: interface, lookups, proxy, trusted exits, baseline, preflight | `include/EgressDialog.hpp`, `src/EgressDialog.cpp` | compiles; **unverified visually** |
| App shell, sidebar + stack, roster page | `src/Shell*.cpp` | compiles; **unverified visually** |
| Cases page: status line, exposure roll-up, maintenance line, case list | `src/Shell_zones.cpp`, `src/Shell_handlers.cpp` | compiles; **unverified visually** |
| Add a case: paste a URL, pick the broker, tick what it exposes | `include/AddCaseDialog.hpp`, `src/AddCaseDialog.cpp` | compiles; **unverified visually** |

The GUI has been compiled but never *seen* — there's no display in the
environment it was built in. Compiling is one channel of evidence; eyes are the
other, and only the case where both agree counts as working.

## Next

Reading the mailbox for replies, so an answer does not have to be recorded by
hand before a follow-up falls due · page rules for more people-search sites, so
the unattended rechecks have more they can read.

**The roster is 724 companies; it is not 724 checkable listings.** California
compels the list: 625 of them are on the state's registry as of 30 October 2026,
and 56 more were in 2025 and are not now. Those are kept, since you may be
mid-request with one, and no longer say "CA registered".
Another 42 are people-search and public-records sites that California's file does
not have. Those were added by hand, and each one's `notes` says what its removal
asks for and where that was read. Most of those companies are bulk data brokers with no
page a person appears on -- there is nothing to fetch and nothing to verify. The
verification half of this program reaches the people-search subset, and reaching
even those needs page rules a human has to write by reading live pages. That work
is still the gate, and it is the only part of this no session can do.

**A check needs your own details before it can confirm a presence.** A rule with
`needs_needle` asks that the listing's own identifiers appear on the page, which
is what turns "this looks like a profile page" into "this is YOUR profile page".
Until profile storage lands, those brokers answer `NoNeedles` -- indeterminate,
never a removal, and shown in the maintenance line rather than counted as clean.

**Name lookups need a SOCKS5 proxy.** The stock Debian/Ubuntu libcurl is built
with the threaded resolver rather than c-ares, so `CURLOPT_DNS_SERVERS` returns
`CURLE_NOT_BUILT_IN` and a pinned resolver silently would not take effect. A
pinned resolver that did not pin is the host resolver, which is refused by
design -- so this app refuses it too, loudly, rather than fetching anyway. That
leaves `socks5h://`, where the proxy resolves and the name never leaves this
machine at all. Most commercial VPNs publish a SOCKS5 endpoint; an `ssh -D` also
works. `delr --netcheck` reports whether your libcurl can pin, and the settings window
says so plainly rather than letting you choose something that would not take
effect.

The check goes out through a tunnel or it does not go out. `core/Egress` decides
that as a pure function of a configured policy and an observation somebody else
made, so the whole leak-or-not decision is exercised headless, before any socket
exists to argue with it. Binding to the tunnel is the killswitch — a dead tunnel
*fails* instead of falling back to the default route — and the preflight answers
the question binding cannot: is this the tunnel I meant? A refusal is
`Indeterminate` + `NoTunnel`, which never rounds to "not found", and never counts
against the listing.

Believing a record is gone is its own act, kept apart from recording what a
fetch saw: two consecutive **clean absences** (a page that loaded and did not
have you in it — never a 404, which is a retired slug and not a removal), or one
plus a broker's claim, which is two independent sources rather than one source
twice. Our own fetch then overwrites the claim it agrees with. A `Removed` case
that fetches `Listed` again is the event the whole app exists to catch, and it
opens a successor case rather than editing the old one.

Two invariants the model already enforces, because they cannot be retrofitted
into a report: **indeterminate never rounds to not-found**, and **who says a
record is gone is a field**, not a footnote. A broker's claim, a state
platform's relay of that claim, and our own fetch of the live page are three
different weights of evidence.

## Non-negotiables

- **No telemetry, ever.** The roster channel is download-only. Nothing about
  what you searched, found, or removed leaves your machine. An app that phoned
  home with these results would be a data broker with excellent targeting.
- **No PII in logs.** Log the broker id, the field name, the outcome — never
  the value being matched.
- **Your own data only.** This is not a people-search tool.

## Licence

MIT. See `LICENSE`.
