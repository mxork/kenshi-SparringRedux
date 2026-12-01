#!/usr/bin/env python3
"""Check a SparringRedux testing log.

usage: check_log.py RE_Kenshi_log.txt    ("-" reads standard input)

Reads the "SPAR {json}" lines and checks them against the rules below, written
out again here rather than shared with the plugin. Each `load` event starts a
new game session. Exit status: 0 all rules held, 1 a rule failed, 2 nothing to
check (no spar was started).

R1  more than 2 members only at stage 2+; ranged engagements and ranged
    members only at stage 3+
R2  a fighter is in at most one live spar
R3  start lists at least 2 different members; join only into a live spar
R4  each member gets exactly one leave (load_game voids all)
R5  a fighter seen down leaves for that reason
R6  "winner" is the sole survivor after someone went down; a spar left with
    fewer than 2 members ends at once
R7  a two-fighter spar ends when either leaves
R8  damage between members is scaled by the damage_mult setting in force
    (melee always, bolts at stage 3+); at earlier stages bolts are unchanged
R9  an attack from outside ends the spar, with no further engagements
R10 a fighter is only set on another current member
R11 no spar events for an ended spar (bolt, shoot, shot and trace may mention it)
R12 nothing about earlier spars after load_game
R13 every hook took, and the plugin finished loading
R14 a co-member is never reported as an outsider
R15 while sparring is disabled no spar starts, is joined or goes on; spars end
    "disabled" only then
R16 nobody outside a spar stays on an attack aimed at one squad member (seen in
    two `bystander` traces a second or more apart)
R17 nobody passive or at the health limit is taken into a spar or stays in it,
    and nobody leaves as "hurt" with the limit off
R18 no order to attack another player character is written to a save; those
    taken out for a save are out when it is written; no temporary enemies
    between player characters are found
R19 nothing is said while spoken lines are off

Warnings do not affect the exit status.
"""
import collections
import json
import sys

DEFAULT_MULT = 0.5
# the log has three decimals
TOLERANCE = 0.0015
# queued from hooks, so they can appear anywhere
ASYNC = {"hit", "bolt", "shot", "shoot", "trace"}
SPAR_EVENTS = {"member", "join", "engage", "leave", "end",
               "state", "down", "outsider", "hit"}
FELL = {"ko", "dead", "carried", "hurt"}
DOWN_FLAGS = ("gone", "dead", "ko", "carried", "hurt", "passive")
# TaskType: the two orders that name one opponent
FOCUSED_ATTACKS = {5, 263}
STALE_MS = 1000
# a hit from another thread may be logged just after its spar ended
LATE_HIT_MS = 250
# A fighter who never engages is only dropped after the plugin's allowed time not
# fighting (a setting; 3 s by default), so "ended early" has to allow for it.
EARLY_MS = 6000
EARLY_MARGIN_MS = 2500


def early_ms(r):
    # the three limit_* names are from logs made before there was one time
    limits = r.get("limit_timeout",
                   r.get("limit_grace", 3000) + r.get("limit_idle", 500))
    return max(EARLY_MS, limits + EARLY_MARGIN_MS)


def scaled(before, after, mult):
    return abs(after - before * mult) <= TOLERANCE + 1e-6 * abs(before)


def unchanged(before, after):
    return abs(after - before) <= TOLERANCE + 1e-6 * abs(before)


class Spar:
    def __init__(self, number, start):
        self.id = number
        self.start_t = start["t"]
        self.members = set()
        self.ever = set()
        self.peak = 0
        self.leaves = []          # (id, why)
        self.short = None         # (rule, why of the leave that did it)
        self.short_reported = False
        self.outsider = None      # n of the outsider event
        self.outsider_reported = False
        self.fell = False

    def add(self, fighter):
        self.members.add(fighter)
        self.ever.add(fighter)
        self.peak = max(self.peak, len(self.members))


class Session:
    """One run of the game: everything from a `load` to the next."""

    def __init__(self, load):
        self.load = load
        # builds from before the single build said which stage they were
        self.stage = load.get("stage", 3) if load else None
        self.loaded = False
        self.mult = load.get("damage_mult", DEFAULT_MULT) if load else DEFAULT_MULT
        self.enabled = load.get("enabled", True) if load else True
        self.early = early_ms(load or {})
        self.live = {}
        self.ended = {}           # spar -> end time
        self.outsiders = set()    # spars an outsider attacked
        self.voided = set()       # spars from before a load_game
        self.health_limit = (load or {}).get("health_limit", 0)
        self.speech = (load or {}).get("speech", True)
        self.downs = {}           # (spar, id) -> (n, true flags)
        self.members_seen = {}    # (spar, id) -> n, still without a member event
        self.ranged = {}          # (spar, id) -> n
        self.shot = set()         # (spar, id) that fired
        self.unfought = {}        # (spar, id) -> n of an engage with no effect yet
        self.last_n = 0
        self.attacking = {}       # name -> (target, time first seen) when not sparring


class Checker:
    def __init__(self):
        self.failures = []
        self.warnings = []
        self.counts = collections.Counter()
        self.staggers = []
        self.sessions = []
        self.session = None

    def fail(self, n, rule, message):
        self.failures.append((n, rule, message))
        print("FAIL n=%s %s: %s" % (n, rule, message))

    def warn(self, n, message):
        self.warnings.append((n, message))
        print("warn n=%s: %s" % (n, message))

    def begin(self, load):
        self.finish()
        self.session = Session(load)
        self.sessions.append(self.session)

    # ---- one event ----

    def event(self, r):
        e, n = r["e"], r["n"]
        if e == "load":
            self.begin(r)
            return
        if self.session is None:
            self.begin(None)
            self.fail(n, "R13", "SPAR lines before any load event")
        s = self.session
        s.last_n = n

        if e == "load_game":
            self.load_game()
            return
        if e not in ASYNC:
            self.in_order(r)

        if e in ("start", "join"):
            s.attacking.clear()
        if e == "trace" and r.get("fn") == "bystander":
            self.on_bystander(r)

        spar = r.get("s")
        if spar and spar in s.voided and e != "trace":
            self.fail(n, "R12", "%s for spar %s from before load_game" % (e, spar))
            return

        if e in SPAR_EVENTS and spar not in s.live:
            if e == "engage" and spar in s.outsiders:
                self.fail(n, "R9", "engage in spar %s after an outsider attack" % spar)
            if e == "join":
                self.fail(n, "R3", "join into spar %s, which is not live" % spar)
            elif spar not in s.ended:
                self.fail(n, "R11", "%s for spar %s, which never started" % (e, spar))
            elif e != "hit" or r["t"] - s.ended[spar] > LATE_HIT_MS:
                self.fail(n, "R11", "%s for spar %s after it ended" % (e, spar))
            if e == "hit":
                self.on_hit(r)
            return

        handler = getattr(self, "on_" + e, None)
        if handler:
            handler(r)

    def in_order(self, r):
        """Checks that something due at once was not overtaken by `r`."""
        s = self.session
        e, n, spar = r["e"], r["n"], r.get("s")

        for live in s.live.values():
            # the one giving up and the winner speak before the spar is ended
            parting = e == "say" and r.get("occasion") in ("yield", "win")
            own = spar == live.id and (e in ("leave", "end") or parting)
            if own or e == "restore": # only older logs have these
                continue
            if live.short and not live.short_reported:
                live.short_reported = True
                self.fail(n, live.short[0], "spar %s has fewer than 2 members but did not "
                          "end before this %s" % (live.id, e))
            if live.outsider and not live.outsider_reported:
                live.outsider_reported = True
                self.fail(n, "R9", "spar %s did not end straight after the outsider "
                          "attack (n=%s); next came %s" % (live.id, live.outsider, e))

        # all downs of a frame are logged first, then the leaves, then states
        if e in ("state", "press"):
            self.unanswered_downs()
        elif e == "down" and (spar, r.get("id")) in s.downs:
            self.unanswered_downs()

    def unanswered_downs(self, spar=None):
        s = self.session
        for key in sorted(s.downs):
            if spar is None or key[0] == spar:
                n, _ = s.downs.pop(key)
                self.fail(n, "R5", "fighter %s was down in spar %s but did not leave"
                          % (key[1], key[0]))

    def on_bystander(self, r):
        s = self.session
        name, at = r["name"], r["action_at"]
        if not (r["player"] and r["action"] in FOCUSED_ATTACKS and at):
            s.attacking.pop(name, None)
            return
        seen = s.attacking.get(name)
        if not seen or seen[0] != at:
            s.attacking[name] = (at, r["t"])
        elif seen[1] is not None and r["t"] - seen[1] >= STALE_MS:
            self.fail(r["n"], "R16", "%s, not sparring, is still on an attack order "
                      "against fighter %s" % (name, at))
            s.attacking[name] = (at, None)  # once is enough

    def on_hook(self, r):
        if r["ok"] is not True:
            self.fail(r["n"], "R13", "hook %s failed" % r["name"])

    def on_settings(self, r):
        s = self.session
        s.mult = r["damage_mult"]
        s.enabled = r["enabled"]
        s.early = early_ms(r)
        s.health_limit = r.get("health_limit", 0)
        s.speech = r.get("speech", True)

    def on_say(self, r):
        if not self.session.speech:
            self.fail(r["n"], "R19", "fighter %s said a line while spoken lines are off"
                      % r["id"])

    def on_order_written(self, r):
        self.fail(r["n"], "R18", "an order of %s against a player character was "
                  "written to a save" % r["name"])

    def on_save_game(self, r):
        if "held" not in r:
            return
        if r["written"] < r["characters"]:
            self.fail(r["n"], "R18", "orders held for %s characters, but only %s were "
                      "written while they were out" % (r["characters"], r["written"]))
        if r["temp_enemies"]:
            self.fail(r["n"], "R18", "%s temporary enemies between player characters"
                      % r["temp_enemies"])

    def at_limit(self, r):
        limit = self.session.health_limit
        # the log has three decimals
        return limit > 0 and "health" in r and r["health"] * 100 <= limit - 0.1

    def disabled(self, r):
        if not self.session.enabled:
            self.fail(r["n"], "R15", "%s in spar %s while sparring is disabled"
                      % (r["e"], r["s"]))

    def on_loaded(self, r):
        self.session.loaded = True

    def elsewhere(self, n, fighter, spar):
        for other in self.session.live.values():
            if other.id != spar and fighter in other.members:
                self.fail(n, "R2", "fighter %s is in spar %s and spar %s"
                          % (fighter, other.id, spar))

    def on_start(self, r):
        s = self.session
        n, spar, members = r["n"], r["s"], r["members"]
        self.counts["spars"] += 1
        self.disabled(r)
        if len(members) < 2 or len(set(members)) != len(members):
            self.fail(n, "R3", "start must list at least 2 different members, not %s" % members)
        if len(members) > 2 and s.stage is not None and s.stage < 2:
            self.fail(n, "R1", "%d members at stage %s" % (len(members), s.stage))
        if spar in s.live or spar in s.ended:
            self.fail(n, "R3", "spar number %s used again" % spar)
        new = Spar(spar, r)
        for fighter in members:
            self.elsewhere(n, fighter, spar)
            new.add(fighter)
            s.members_seen[(spar, fighter)] = n
        s.live[spar] = new

    def on_join(self, r):
        s = self.session
        n, spar, fighter = r["n"], r["s"], r["id"]
        live = s.live[spar]
        self.disabled(r)
        if fighter in live.members:
            self.fail(n, "R3", "fighter %s joined spar %s twice" % (fighter, spar))
        if r["target"] == fighter or r["target"] not in live.members:
            self.fail(n, "R3", "join target %s is not another member of spar %s"
                      % (r["target"], spar))
        self.elsewhere(n, fighter, spar)
        live.add(fighter)
        s.members_seen[(spar, fighter)] = n
        if len(live.members) > 2 and s.stage is not None and s.stage < 2:
            self.fail(n, "R1", "%d members at stage %s" % (len(live.members), s.stage))

    def on_member(self, r):
        s = self.session
        key = (r["s"], r["id"])
        if r["id"] not in s.live[r["s"]].members:
            self.fail(r["n"], "R3", "member event for %s, not listed in spar %s"
                      % (r["id"], r["s"]))
            return
        s.members_seen.pop(key, None)
        if r.get("passive"):
            self.fail(r["n"], "R17", "fighter %s taken into spar %s while passive"
                      % (r["id"], r["s"]))
        if self.at_limit(r):
            self.fail(r["n"], "R17", "fighter %s taken into spar %s at the health limit"
                      % (r["id"], r["s"]))
        if r["ranged"]:
            if s.stage is not None and s.stage < 3:
                self.fail(r["n"], "R1", "ranged member at stage %s" % s.stage)
            s.ranged[key] = r["n"]

    def on_engage(self, r):
        s = self.session
        n, spar, fighter, opp = r["n"], r["s"], r["id"], r["opp"]
        live = s.live[spar]
        self.disabled(r)
        if live.outsider:
            self.fail(n, "R9", "engage in spar %s after an outsider attack" % spar)
        if fighter not in live.members:
            self.fail(n, "R10", "fighter %s is not in spar %s" % (fighter, spar))
        if opp == fighter or opp not in live.members:
            self.fail(n, "R10", "fighter %s set on %s, not another member of spar %s"
                      % (fighter, opp, spar))
        how = r["how"]
        if how in ("ranged_order", "ranged_target") and s.stage is not None and s.stage < 3:
            self.fail(n, "R1", "engage how=%s at stage %s" % (how, s.stage))
        if how not in ("none", "turret") and not (r["cc_after"] or r["melee_after"] or r["ranged_after"]):
            s.unfought[(spar, fighter)] = n

    def on_leave(self, r):
        s = self.session
        n, spar, fighter, why = r["n"], r["s"], r["id"], r["why"]
        live = s.live[spar]
        key = (spar, fighter)
        if key in s.downs:
            down_n, flags = s.downs.pop(key)
            if why not in flags:
                self.fail(n, "R5", "fighter %s left as %s, but was down (n=%s) as %s"
                          % (fighter, why, down_n, "/".join(flags) or "nothing"))
        if fighter not in live.members:
            self.fail(n, "R4", "fighter %s left spar %s without being in it" % (fighter, spar))
            return
        if why == "hurt" and not s.health_limit:
            self.fail(n, "R17", "fighter %s left as hurt with the health limit off" % fighter)
        before = len(live.members)
        live.members.remove(fighter)
        live.leaves.append((fighter, why))
        live.fell = live.fell or why in FELL
        if len(live.members) < 2 and not live.short:
            live.short = ("R7" if live.peak == 2 and before == 2 else "R6", why)

    def on_end(self, r):
        s = self.session
        n, spar, why, winner = r["n"], r["s"], r["why"], r["winner"]
        live = s.live.pop(spar)
        s.ended[spar] = r["t"]
        self.unanswered_downs(spar)
        if live.members:
            self.fail(n, "R4", "spar %s ended but %s never left" % (spar, sorted(live.members)))

        survivors = [i for i, w in live.leaves if w == "session_end"]
        if why == "winner":
            others = live.ever - {winner}
            gone_first = {i for i, w in live.leaves if w != "session_end"}
            if survivors != [winner] or others != gone_first:
                self.fail(n, "R6", "winner %s is not the sole survivor of spar %s"
                          % (winner, spar))
            if not live.fell:
                self.fail(n, "R6", "winner declared though nobody went down")
        else:
            if winner != 0:
                self.fail(n, "R6", "end why=%s names a winner (%s)" % (why, winner))
            if why == "draw" and survivors:
                self.fail(n, "R6", "draw, but %s was still standing" % survivors)
            if why == "draw" and not live.fell:
                self.warn(n, "spar %s ended as a draw though nobody went down" % spar)
            if why == "abandoned" and live.short and live.short[1] in FELL:
                self.fail(n, "R6", "the last opponent went down, but spar %s ended as "
                          "abandoned" % spar)

        if why == "disabled" and s.enabled:
            self.fail(n, "R15", "spar %s ended as disabled while sparring is enabled" % spar)
        if why == "outsider" and not live.outsider:
            self.fail(n, "R9", "end why=outsider without an outsider event")
        if live.outsider and why != "outsider":
            self.fail(n, "R9", "outsider attack, but spar %s ended why=%s" % (spar, why))

        gave_up = any(w in ("idle", "off_target") for _, w in live.leaves)
        age = r["t"] - live.start_t
        if why in ("abandoned", "draw") and gave_up and not live.fell and age <= self.session.early:
            self.warn(n, "spar %s ended %s after %.1f s with nobody down: did the "
                      "engagement fail?" % (spar, why, age / 1000.0))

    def on_down(self, r):
        s = self.session
        key = (r["s"], r["id"])
        if r["id"] not in s.live[r["s"]].members:
            self.fail(r["n"], "R4", "down event for %s, no longer in spar %s"
                      % (r["id"], r["s"]))
            return
        s.downs[key] = (r["n"], [f for f in DOWN_FLAGS if r.get(f)])

    def on_state(self, r):
        s = self.session
        key = (r["s"], r["id"])
        self.disabled(r)
        if r["id"] not in s.live[r["s"]].members:
            self.fail(r["n"], "R4", "state for %s, no longer in spar %s" % (r["id"], r["s"]))
            return
        if self.at_limit(r):
            self.fail(r["n"], "R17", "fighter %s still in spar %s at the health limit"
                      % (r["id"], r["s"]))
        if r["combat"] or r["cc"] or r["melee"] or r["ranged_mode"]:
            s.unfought.pop(key, None)

    def on_outsider(self, r):
        s = self.session
        n, spar = r["n"], r["s"]
        live = s.live[spar]
        self.warn(n, "outsider %r (id %s) ended spar %s via %s: was it a real attack?"
                  % (r["attacker_name"], r["attacker"], spar, r["via"]))
        if r["attacker"] and r["attacker"] in live.members:
            self.fail(n, "R14", "co-member %s of spar %s reported as an outsider"
                      % (r["attacker"], spar))
        live.outsider = n
        s.outsiders.add(spar)

    def on_hit(self, r):
        self.counts["hits"] += 1
        if r["before"] is None or r["after"] is None:
            self.warn(r["n"], "hit with a damage that is not a number")
        elif not scaled(r["before"], r["after"], self.session.mult):
            self.fail(r["n"], "R8", "hit damage %s became %s, expected x%s"
                      % (r["before"], r["after"], self.session.mult))

    def on_bolt(self, r):
        s = self.session
        self.counts["bolts"] += 1
        n, before, after = r["n"], r["before"], r["after"]
        if s.stage is None:
            return
        if before is None or after is None:
            self.warn(n, "bolt with a damage that is not a number")
        elif s.stage >= 3 and r["same"]:
            if not scaled(before, after, s.mult):
                self.fail(n, "R8", "bolt between members: %s became %s, expected x%s"
                          % (before, after, s.mult))
        elif not unchanged(before, after):
            self.fail(n, "R8", "bolt damage changed from %s to %s (stage %s, same=%s)"
                      % (before, after, s.stage, r["same"]))

    def on_shot(self, r):
        self.counts["shots"] += 1

    def on_stagger(self, r):
        self.staggers.append(r)

    def on_shoot(self, r):
        self.counts["shoots"] += 1
        self.session.shot.add((r["s"], r["a"]))

    def load_game(self):
        s = self.session
        s.voided.update(s.live)
        s.voided.update(s.ended)
        # fighters never fighting are still worth reporting
        self.leftovers()
        s.live.clear()
        s.ended.clear()
        s.downs.clear()
        s.members_seen.clear()

    # ---- end of a game session ----

    def leftovers(self):
        s = self.session
        for key, n in sorted(s.unfought.items()):
            self.warn(n, "fighter %s was told to engage in spar %s and was never seen "
                      "in combat" % (key[1], key[0]))
        # shoot events come from a hook that only a trace build installs
        if s.stage is not None and s.stage >= 3 and s.load.get("trace"):
            for key, n in sorted(s.ranged.items()):
                if key not in s.shot:
                    self.warn(n, "ranged fighter %s in spar %s never shot" % (key[1], key[0]))
        s.unfought.clear()
        s.ranged.clear()

    def finish(self):
        s = self.session
        if s is None:
            return
        if s.load and not s.loaded:
            self.fail(s.last_n, "R13", "the plugin never reported `loaded`")
        self.unanswered_downs()
        for live in s.live.values():
            if live.short and not live.short_reported:
                self.fail(s.last_n, live.short[0], "spar %s has fewer than 2 members and "
                          "never ended" % live.id)
            if live.outsider and not live.outsider_reported:
                self.fail(live.outsider, "R9", "spar %s did not end after the outsider "
                          "attack" % live.id)
        for key, n in sorted(s.members_seen.items()):
            self.warn(n, "fighter %s in spar %s has no member event" % (key[1], key[0]))
        self.leftovers()
        self.session = None

    # ---- the whole log ----

    def read(self, stream):
        for number, line in enumerate(stream, 1):
            start = line.find("SPAR {")
            if start < 0:
                continue
            record = None
            try:
                record = json.loads(line[start + 5:])
                self.event(record)
            except (ValueError, KeyError, TypeError) as error:
                n = record.get("n", "?") if isinstance(record, dict) else "?"
                self.fail(n, "parse", "line %d unreadable: %r" % (number, error))
        self.finish()

    def summary(self):
        for session in self.sessions:
            load = session.load
            if load:
                print("load: stage=%s %s" % (session.stage, " ".join(
                    "%s=%s" % (k, load[k]) for k in
                    ("version", "trace", "debug", "enabled", "damage_mult", "limit_idle",
                     "limit_off", "limit_grace", "limit_timeout", "portrait_mark", "group_left", "group_top") if k in load)))
            else:
                print("load: none")
        print("%d spars, %d hits, %d bolts, %d shots, %d shoots"
              % tuple(self.counts[k] for k in ("spars", "hits", "bolts", "shots", "shoots")))
        if self.staggers:
            # "lost" only among those who were fighting just before
            had = [r for r in self.staggers if r["had_fight"]]
            print("%d staggers, longest %d ms; of %d while fighting: %d lost combat, "
                  "%d lost target, %d left" % (
                      len(self.staggers), max(r["ms"] for r in self.staggers), len(had),
                      sum(r["lost_combat"] for r in had), sum(r["lost_target"] for r in had),
                      sum(r["left"] for r in had)))
        print("%d warnings, %d failures" % (len(self.warnings), len(self.failures)))


def main(args):
    if len(args) != 1:
        print(__doc__)
        return 2
    checker = Checker()
    if args[0] == "-":
        checker.read(sys.stdin)
    else:
        with open(args[0], encoding="utf-8", errors="replace") as stream:
            checker.read(stream)
    checker.summary()
    if checker.failures:
        return 1
    if not checker.counts["spars"]:
        print("nothing to check: no spar was started")
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
