#!/usr/bin/env python3
"""Tests of check_log.py: each rule accepts a good log and rejects a broken one.

usage: test_check_log.py SAMPLE_LOG    (the output of sample_log.cpp)
"""
import json
import os
import subprocess
import sys

CHECKER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "check_log.py")

checks = 0
failures = 0


def ev(e, **fields):
    fields["e"] = e
    return fields


def load(stage=3, trace=1):
    return [ev("load", version="0.1", stage=stage, trace=trace, ranged_engage=1,
               ranged_force=1, outsider_ends=1, damage_mult=0.5),
            ev("hook", name="Character::update", ok=True), ev("loaded")]


def member(s, i, ranged=False):
    return ev("member", s=s, id=i, name="F%d" % i, ranged=ranged, crossbow=ranged,
              use_ranged=ranged, ranged_order=ranged, hold=False, passive=False, health=1.0)


def engage(s, i, opp, why="start", how="melee", effect=True):
    r = ev("engage", s=s, id=i, opp=opp, why=why, how=how)
    if how != "none":
        r.update(target_now=opp, cc_after=effect, melee_after=effect, ranged_after=False)
    return r


def start(s=1, a=1, b=2):
    return [ev("start", s=s, members=[a, b]), member(s, a), member(s, b),
            engage(s, a, b), engage(s, b, a)]


def join(s=1, i=3, target=1, ranged=False, how="melee"):
    return [ev("join", s=s, id=i, target=target), member(s, i, ranged),
            engage(s, i, target, "join", how)]


def state(s, i, opp, combat=True, dying=False):
    return ev("state", s=s, id=i, opp=opp, target=opp, combat=combat, cc=combat,
              melee=combat, ranged_mode=False, ko=False, is_down=False, dying=dying,
              blood=75, dist=10, cstate=1, current=opp, idle_ms=0, off_ms=0, grace_ms=0)


def down(s, i, flag="ko", dying=False):
    r = ev("down", s=s, id=i, gone=False, dead=False, ko=False, carried=False, dying=dying)
    r[flag] = True
    return r


def leave(s, i, why="session_end"):
    return [ev("leave", s=s, id=i, why=why, stopped=True)]


def end(s, why, winner=0):
    return ev("end", s=s, why=why, winner=winner)


def hit(s=1, a=1, v=2, before=10.0, after=5.0):
    return ev("hit", s=s, kind="melee", a=a, v=v, before=before, after=after)


def bolt(s=1, a=1, v=2, same=True, before=10.0, after=5.0, dying=False):
    return ev("bolt", s=s, a=a, v=v, same=same, owner_from_shot=True,
              attacker_is_shooter=True, before=before, after=after, blood_before=75,
              blood=70, area=1, dying=dying, dead=False, severed=False)


def shoot(s=1, a=1):
    return ev("shoot", s=s, a=a, target=2, any=True)


def outsider(s=1, victim=1, attacker=0, via="melee_hit"):
    return ev("outsider", s=s, victim=victim, attacker=attacker, attacker_name="Bandit",
              via=via)


def won(s=1, loser=2, winner=1, why="ko"):
    return ([down(s, loser, why)] + leave(s, loser, why) + leave(s, winner)
            + [end(s, "winner", winner)])


def ended(s, why, *fighters):
    out = []
    for i in fighters:
        out += leave(s, i)
    return out + [end(s, why)]


def flatten(parts):
    out = []
    for part in parts:
        if isinstance(part, list):
            out += flatten(part)
        else:
            out.append(part)
    return out


def text(parts, step=100):
    lines = ["some unrelated line"]
    for n, record in enumerate(flatten(parts), 1):
        record = dict(record)
        record.setdefault("n", n)
        record.setdefault("t", n * step)
        lines.append("00.000 SPAR " + json.dumps(record))
    return "\n".join(lines) + "\n"


def run(log):
    p = subprocess.run([sys.executable, CHECKER, "-"], input=log, capture_output=True,
                       text=True)
    return p.returncode, p.stdout + p.stderr


def expect(name, parts, status, contains=(), absent=(), step=100):
    global checks, failures
    checks += 1
    code, out = run(parts if isinstance(parts, str) else text(parts, step))
    wrong = []
    if code != status:
        wrong.append("exit %d, expected %d" % (code, status))
    wrong += ["output lacks %r" % c for c in contains if c not in out]
    wrong += ["output has %r" % c for c in absent if c in out]
    if "Traceback" in out:
        wrong.append("traceback")
    if wrong:
        failures += 1
        print("FAIL %s: %s\n%s" % (name, "; ".join(wrong), out))


def good(name, *parts, **kw):
    kw.setdefault("absent", ("FAIL",))
    expect(name, list(parts), 0, **kw)


def bad(name, rule, *parts, **kw):
    expect(name, list(parts), 1, contains=(" %s: " % rule,), **kw)


def warns(name, message, *parts, **kw):
    expect(name, list(parts), 0, contains=("warn ", message), absent=("FAIL",), **kw)


def quiet(name, message, *parts, **kw):
    expect(name, list(parts), 0, absent=("FAIL", message), **kw)


def rules():
    pair = [load(), start()]
    three = [load(), start(), join()]

    good("a spar to a winner", pair, hit(), won(),
         contains=("stage=3", "1 spars, 1 hits, 0 bolts, 0 shots", "0 failures"))
    expect("empty log", "nothing here\n", 2)
    expect("loaded, no spar", [load()], 2)
    expect("unreadable line", "SPAR {not json\n", 1, contains=(" parse: ",))
    expect("missing field", [load(), ev("start", s=1)], 1, contains=("n=4 parse",))

    # R1
    good("R1 pair at stage 1", load(1), start(), won())
    good("R1 group at stage 2", load(2), start(), join(), ended(1, "other", 1, 2, 3))
    bad("R1 group at stage 1", "R1", load(1), start(), join(), ended(1, "other", 1, 2, 3))
    good("R1 ranged at stage 3", three[:1], start(), join(ranged=True, how="ranged_order"),
         shoot(1, 3), ended(1, "other", 1, 2, 3))
    for how in ("ranged_order", "ranged_target"):
        bad("R1 %s at stage 2" % how, "R1", load(2), start(), join(how=how),
            ended(1, "other", 1, 2, 3))
    bad("R1 ranged member at stage 2", "R1", load(2), start(), join(ranged=True),
        ended(1, "other", 1, 2, 3))

    # R2
    good("R2 two spars apart", pair, start(2, 3, 4), won(), won(2, 4, 3))
    bad("R2 in two spars", "R2", pair, start(2, 2, 3), won(), won(2, 3, 2))
    bad("R2 joined without leaving", "R2", pair, start(2, 3, 4), join(2, 1, 3))
    good("R2 switching", pair, start(2, 3, 4), leave(1, 1, "switched"), leave(1, 2),
         end(1, "abandoned"), join(2, 1, 3), ended(2, "other", 3, 4, 1))

    # R3
    group = [ev("start", s=1, members=[1, 2, 3]), member(1, 1), member(1, 2), member(1, 3),
             engage(1, 1, 2), engage(1, 2, 1), engage(1, 3, 1)]
    good("R3 three at start", load(), group, leave(1, 3, "idle"))
    bad("R1 three at start, stage 1", "R1", load(1), group)
    bad("R3 one at start", "R3", load(), ev("start", s=1, members=[1]))
    bad("R3 same twice", "R3", load(), ev("start", s=1, members=[1, 1]))
    bad("R3 join unknown spar", "R3", pair, join(7))
    bad("R3 join ended spar", "R3", pair, won(), join())
    bad("R3 join twice", "R3", three, join())

    # R4
    bad("R4 leaves twice", "R4", three, leave(1, 3, "idle"), leave(1, 3, "idle"))
    bad("R4 never left", "R4", pair, leave(1, 1), end(1, "other"))
    good("R4 load_game voids", pair, leave(1, 1),
         ev("load_game", spars=1, main=True))
    good("R4 still running at end of log", pair, state(1, 1, 2))

    # R17
    def limit(percent, *events):
        return [dict(load()[0], health_limit=percent), load()[1:]] + list(events)
    opening = start()
    good("R17 above the limit", limit(25, opening, state(1, 1, 2)))
    bad("R17 member at the limit", "R17", limit(25, ev("start", s=1, members=[1, 2]),
        dict(member(1, 1), health=0.2), member(1, 2)))
    bad("R17 member passive", "R17", load(), ev("start", s=1, members=[1, 2]),
        dict(member(1, 1), passive=True), member(1, 2))
    bad("R17 stays when hurt", "R17", limit(25, opening,
        dict(state(1, 1, 2), health=0.1)))
    bad("R17 hurt with the limit off", "R17", pair, leave(1, 2, "hurt"), leave(1, 1),
        end(1, "winner", 1))
    good("R17 hurt gives a winner", limit(25, opening, down(1, 2, "hurt"),
         leave(1, 2, "hurt"), leave(1, 1), end(1, "winner", 1)))
    good("R17 passive is not a fall", pair, down(1, 2, "passive"),
         leave(1, 2, "passive"), leave(1, 1), end(1, "abandoned"))

    # R5
    for why in ("ko", "dead", "carried"):
        good("R5 " + why, pair, won(why=why))
    bad("R5 never left", "R5", three, down(1, 2), state(1, 1, 2))
    bad("R5 down at end of log", "R5", three, down(1, 2))
    bad("R5 down again", "R5", three, down(1, 2), down(1, 2))
    bad("R5 wrong reason", "R5", pair, down(1, 2), leave(1, 2, "idle"), leave(1, 1),
        end(1, "abandoned"))
    good("R5 two down at once", pair, down(1, 1), down(1, 2), leave(1, 1, "ko"),
         leave(1, 2, "ko"), end(1, "draw"))

    # R6
    good("R6 group winner", three, down(1, 2), leave(1, 2, "ko"),
         engage(1, 1, 3, "retarget"), down(1, 3), leave(1, 3, "ko"), leave(1, 1),
         end(1, "winner", 1))
    bad("R6 wrong winner", "R6", pair, down(1, 2), leave(1, 2, "ko"), leave(1, 1),
        end(1, "winner", 2))
    bad("R6 nobody fell", "R6", pair, leave(1, 2, "idle"), leave(1, 1), end(1, "winner", 1))
    bad("R6 winner among several", "R6", three, down(1, 2), leave(1, 2, "ko"),
        leave(1, 1), leave(1, 3), end(1, "winner", 1))
    bad("R6 winner named without win", "R6", pair, leave(1, 1), leave(1, 2),
        end(1, "other", 1))
    bad("R6 abandoned after a KO", "R6", pair, down(1, 2), leave(1, 2, "ko"), leave(1, 1),
        end(1, "abandoned"))
    bad("R6 draw with a survivor", "R6", pair, down(1, 2), leave(1, 2, "ko"), leave(1, 1),
        end(1, "draw"))
    shrunk = [three, down(1, 2), leave(1, 2, "ko"), down(1, 3), leave(1, 3, "ko")]
    bad("R6 group shrinks and goes on", "R6", shrunk, state(1, 1, 3))
    bad("R6 group shrinks, log ends", "R6", shrunk)

    # R7
    good("R7 idle ends a pair", pair, leave(1, 2, "idle"), leave(1, 1), end(1, "abandoned"))
    bad("R7 pair goes on", "R7", pair, leave(1, 2, "idle"), state(1, 1, 2))
    bad("R7 pair never ends", "R7", pair, leave(1, 2, "off_target"))
    good("R7 async lines before the end", pair, leave(1, 2, "idle"), shoot(1, 2),
         bolt(1, 2, 1, same=False, after=10.0), leave(1, 1), end(1, "abandoned"))

    # R8
    good("R8 melee halved", pair, hit(before=0.333, after=0.167), won())
    bad("R8 melee not halved", "R8", pair, hit(after=10.0), won())
    bad("R8 melee off a little", "R8", pair, hit(before=100.0, after=50.01), won())
    good("R8 bolt halved at 3", pair, bolt(), won())
    bad("R8 bolt not halved at 3", "R8", pair, bolt(after=10.0), won())
    good("R8 stray bolt untouched", pair, bolt(a=9, same=False, after=10.0), won())
    bad("R8 stray bolt halved", "R8", pair, bolt(a=9, same=False), won())
    for stage in (1, 2):
        good("R8 bolt untouched at %d" % stage, load(stage), start(), bolt(after=10.0), won())
        bad("R8 bolt halved at %d" % stage, "R8", load(stage), start(), bolt(), won())

    # R9
    attacked = [pair, outsider()]
    good("R9 outsider ends it", attacked, ended(1, "outsider", 1, 2),
         contains=("was it a real attack",))
    bad("R9 spar goes on", "R9", attacked, state(1, 1, 2))
    bad("R9 log ends", "R9", attacked)
    bad("R9 other reason", "R9", attacked, ended(1, "other", 1, 2))
    bad("R9 engage before end", "R9", attacked, engage(1, 1, 2, "retarget"),
        ended(1, "outsider", 1, 2))
    bad("R9 engage after end", "R9", attacked, ended(1, "outsider", 1, 2), engage(1, 1, 2))
    bad("R9 end without outsider", "R9", pair, ended(1, "outsider", 1, 2))

    # R10
    good("R10 adopt", three, engage(1, 1, 3, "adopt", "none"))
    bad("R10 itself", "R10", pair, engage(1, 1, 1, "retarget"))
    bad("R10 stranger", "R10", pair, engage(1, 1, 5, "retarget"))
    bad("R10 someone who left", "R10", three, leave(1, 3, "idle"),
        engage(1, 1, 3, "retarget"))
    bad("R10 fighter not a member", "R10", pair, engage(1, 5, 1, "retarget"))

    # R11
    good("R11 late lines allowed", pair, won(), bolt(same=False, after=10.0), shoot(),
         ev("shot", a=1, v=2, s=1, same=False, on_purpose=True, main=False),
         ev("trace", fn="setTarget", id=1))
    for name, late in (("state", state(1, 1, 2)),
                       ("leave", ev("leave", s=1, id=1, why="idle")),
                       ("down", down(1, 1)), ("outsider", outsider()),
                       ("member", member(1, 1)), ("end", end(1, "other")),
                       ("engage", engage(1, 1, 2))):
        bad("R11 late " + name, "R11", pair, won(), late)
    bad("R11 unknown spar", "R11", pair, state(9, 1, 2))
    good("R11 hit just after the end", pair, won(), hit())
    bad("R11 hit long after the end", "R11", pair, won(), hit(), step=1000)

    # R12
    reload = [pair, ev("load_game", spars=1, main=True)]
    good("R12 new spar after load", reload, start(2, 3, 4), won(2, 4, 3),
         bolt(0, same=False, after=10.0))
    bad("R12 state of old spar", "R12", reload, state(1, 1, 2))
    bad("R12 end of old spar", "R12", reload, end(1, "other"))
    bad("R12 old bolt", "R12", reload, bolt(1, same=False, after=10.0))
    bad("R12 ended spar too", "R12", pair, won(), ev("load_game", spars=0, main=True),
        shoot())
    good("R12 a new game session may reuse numbers", pair, load(), start(), won())

    # R13
    bad("R13 hook failed", "R13", load()[0], ev("hook", name="X", ok=False), ev("loaded"),
        start(), won())
    bad("R13 no loaded", "R13", load()[:2], start(), won())
    bad("R13 second session not loaded", "R13", pair, won(), load()[:2])
    bad("R13 no load", "R13", start(), won())
    bad("R13 hook failure without spars", "R13", load(),
        ev("hook", name="X", ok=False))

    # R14
    stray = ev("shot", a=2, v=1, s=1, same=True, on_purpose=False, main=False)
    good("R14 stray between co-members", pair, stray, bolt(1, 2, 1), won())
    bad("R14 co-member as outsider", "R14", pair, stray,
        outsider(1, 1, 2, "shot"), ended(1, "outsider", 1, 2))
    good("R14 a known non-member", pair, outsider(1, 1, 7), ended(1, "outsider", 1, 2),
         absent=("FAIL",))


def settings():
    pair = [load(), start()]

    def changed(enabled=True, mult=0.5):
        return ev("settings", enabled=enabled, menu_button=True, group_button=True,
                  damage_mult=mult)

    good("R8 a changed multiplier", pair, hit(), changed(mult=0.25), hit(after=2.5),
         bolt(after=2.5), won())
    bad("R8 old multiplier after a change", "R8", pair, changed(mult=0.25), hit(), won())
    bad("R8 bolt at the old multiplier", "R8", pair, changed(mult=1.0), bolt(), won())
    good("R8 multiplier from load", dict(load()[0], damage_mult=1.0), load()[1:], start(),
         hit(after=10.0), won())
    off = changed(enabled=False)
    good("R15 disabling ends the spar", pair, off, ended(1, "disabled", 1, 2))
    good("R15 enabled again", pair, off, ended(1, "disabled", 1, 2), changed(),
         start(2, 1, 2), won(2))
    bad("R15 start while disabled", "R15", load(), off, start())
    bad("R15 disabled from load", "R15", dict(load()[0], enabled=False), load()[1:], start())
    bad("R15 join while disabled", "R15", pair, off, join())
    bad("R15 spar goes on", "R15", pair, off, state(1, 1, 2))
    bad("R15 ended disabled while enabled", "R15", pair, ended(1, "disabled", 1, 2))


def saves():
    pair = [load(), start()]

    def save(characters=2, written=2, temp=0):
        return ev("save_game", spars=1, held=characters, characters=characters,
                  written=written, temp_enemies=temp, main=True)

    good("R18 saving leaves the spar running", pair, save(), hit(), won())
    bad("R18 an order written", "R18", pair,
        ev("order_written", name="a", task=1, saving=True), save(), won())
    bad("R18 not written while held", "R18", pair, save(written=1), won())
    bad("R18 temporary enemies", "R18", pair, save(temp=2), won())

    def speech(on):
        return ev("settings", enabled=True, menu_button=True, group_button=True,
                  damage_mult=0.5, speech=on)

    line = ev("say", s=1, id=1, occasion="start", line="x")
    good("R19 lines on", pair, speech(True), line, won())
    sorry = ev("say", s=1, id=2, occasion="yield", line="x")
    over = won()
    good("yield line before the end", pair, over[:-1], sorry, over[-1])
    hah = ev("say", s=1, id=1, occasion="win", line="x")
    good("win line before the end", pair, over[:-1], hah, over[-1])
    bad("R19 line while off", "R19", pair, speech(False), line, won())
    bad("R19 off from load", "R19", dict(load()[0], speech=False), load()[1:], start(),
        line, won())


def warnings():
    pair = [load(), start()]
    gave_up = [leave(1, 2, "idle"), leave(1, 1), end(1, "abandoned")]

    warns("early abandon", "engagement fail", pair, gave_up)
    quiet("late abandon", "engagement fail", pair, gave_up, step=3000)
    warns("early draw", "engagement fail", pair, leave(1, 1, "idle"), leave(1, 2, "idle"),
          end(1, "draw"))
    quiet("switching is not a failure", "engagement fail", pair,
          leave(1, 2, "switched"), leave(1, 1), end(1, "abandoned"))

    idle = [load(), ev("start", s=1, members=[1, 2]), member(1, 1), member(1, 2),
            engage(1, 1, 2, effect=False), engage(1, 2, 1)]
    warns("no combat after engage", "never seen in combat", idle, state(1, 1, 2, False))
    quiet("combat seen later", "never seen in combat", idle, state(1, 1, 2, True))

    shooter = [load(), start(), join(ranged=True, how="ranged_order")]
    warns("never shot", "never shot", shooter)
    quiet("shot", "never shot", shooter, shoot(1, 3))
    quiet("no shoot hook without trace", "never shot", load(3, 0), start(),
          join(ranged=True, how="ranged_order"))

    warns("outsider", "real attack", pair, outsider(), ended(1, "outsider", 1, 2))


def turret_engage():
    # a turret user is given no orders, so the line says nothing about their combat
    records = start()
    records[-1] = ev("engage", s=1, id=2, opp=1, why="start", how="turret")
    good("turret engage", load(), records, ended(1, "abandoned", 1, 2))


def bystander(action, at, player=True):
    return ev("trace", fn="bystander", name="F1", player=player, goal=-1,
              action=action, action_at=at)


def stale_orders():
    over = [start(), ended(1, "abandoned", 1, 2)]
    # step is 100 ms a line, so these are padded to a second apart
    gap = [ev("trace", fn="clock")] * 10
    expect("R16 attack order outlives the spar",
           [load(), over, bystander(263, 2), gap, bystander(263, 2)], 1,
           contains=(" R16: ",))
    good("R16 seen once", load(), over, bystander(263, 2))
    good("R16 given up", load(), over, bystander(5, 2), gap, bystander(1, 0), gap,
         bystander(5, 2))
    good("R16 not a squad member", load(), over, bystander(263, 0), gap,
         bystander(263, 0))
    good("R16 not a player", load(), over, bystander(263, 2, False), gap,
         bystander(263, 2, False))


def sample(path):
    with open(path, encoding="utf-8") as stream:
        log = stream.read()
    expect("sample log", log, 0,
           contains=("stage=3", "4 spars, 2 hits, 2 bolts, 2 shots, 2 shoots",
                     "0 failures"), absent=("FAIL", "never shot"))
    # the same trace must fail when damage is not halved
    expect("sample log, damage broken", log.replace('"after":11.850', '"after":23.700'), 1,
           contains=(" R8: ",))


def staggers():
    pair = [load(), start()]
    seen = ev("stagger", s=1, id=2, ms=800, had_fight=True, lost_combat=False,
              lost_target=True, back_ms=100, left=False)
    good("a stagger is counted", pair, seen, won(),
         contains=("1 staggers, longest 800 ms; of 1 while fighting: 0 lost combat, "
                  "1 lost target, 0 left",))


def main(args):
    if len(args) != 1:
        print(__doc__)
        return 2
    rules()
    settings()
    saves()
    warnings()
    stale_orders()
    turret_engage()
    staggers()
    sample(args[0])
    print("test_check_log: %d checks, %d failures" % (checks, failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
