// Native tests of the session rules in src/Spar.h.
//   g++ -std=c++98 -Wall tests/test_spar.cpp -o <tmp>/t && <tmp>/t
#include "../src/Spar.h"

#include <cstdio>
#include <string>

using namespace spar;

static int s_checks = 0;
static int s_failures = 0;
static const char* s_test = "";

static void check(bool ok, const char* what, int line)
{
    ++s_checks;
    if (ok)
        return;
    ++s_failures;
    std::printf("FAIL %s (line %d): %s\n", s_test, line, what);
}
#define CHECK(x) check((x), #x, __LINE__)

// commands as text, nudges left out: "engage s1 1>2 start; leave s1 2 ko; ..."
static std::string text(const Cmds& cmds)
{
    std::string out;
    for (size_t i = 0; i < cmds.size(); ++i)
    {
        const Cmd& c = cmds[i];
        char buf[96];
        switch (c.type)
        {
        case C_ENGAGE:
            std::sprintf(buf, "engage s%d %d>%d %s", c.session, c.id, c.other, engageName(c.why));
            break;
        case C_LEAVE:
            std::sprintf(buf, "leave s%d %d %s", c.session, c.id, leaveName(c.why));
            break;
        case C_END:
            std::sprintf(buf, "end s%d %s %d", c.session, endName(c.why), c.id);
            break;
        default:
            continue;
        }
        if (!out.empty())
            out += "; ";
        out += buf;
    }
    return out;
}

#define CHECK_CMDS(cmds, want) checkCmds((cmds), (want), __LINE__)
static void checkCmds(const Cmds& cmds, const std::string& want, int line)
{
    std::string got = text(cmds);
    ++s_checks;
    if (got == want)
        return;
    ++s_failures;
    std::printf("FAIL %s (line %d):\n  want: %s\n  got:  %s\n", s_test, line,
        want.c_str(), got.c_str());
}

static int count(const Cmds& cmds, CmdType type)
{
    int n = 0;
    for (size_t i = 0; i < cmds.size(); ++i)
        if (cmds[i].type == type)
            ++n;
    return n;
}

static View fighting(int target)
{
    View v;
    v.inCombat = true;
    v.target = target;
    return v;
}

static View standing(int target)
{
    View v;
    v.target = target;
    return v;
}

// every member fighting its current opponent
static Views healthy(const Registry& r)
{
    Views views;
    for (size_t i = 0; i < r.sessions().size(); ++i)
        for (size_t j = 0; j < r.sessions()[i].members.size(); ++j)
        {
            const Member& m = r.sessions()[i].members[j];
            views[m.id] = fighting(m.opp);
        }
    return views;
}

static Cmds tick(Registry& r, int dt, const Views& views)
{
    Cmds out;
    r.tick(dt, views, out);
    return out;
}

static size_t size(const Registry& r, int session)
{
    for (size_t i = 0; i < r.sessions().size(); ++i)
        if (r.sessions()[i].id == session)
            return r.sessions()[i].members.size();
    return 0;
}

static std::vector<int> list(int a, int b, int c = 0, int d = 0, int e = 0)
{
    int all[5] = { a, b, c, d, e };
    std::vector<int> out;
    for (int i = 0; i < 5; ++i)
        if (all[i])
            out.push_back(all[i]);
    return out;
}

static std::vector<int> raw(int a, int b) // keeps zeros
{
    std::vector<int> out;
    out.push_back(a);
    out.push_back(b);
    return out;
}

static void testStart()
{
    s_test = "start";
    Registry r;
    Cmds out;
    CHECK(r.start(list(1, 1), out) == 0);
    CHECK(r.start(raw(0, 1), out) == 0);
    CHECK(r.start(raw(1, -1), out) == 0);
    CHECK(out.empty());
    CHECK(r.sessions().empty());

    int s = r.start(list(1, 2), out);
    CHECK(s > 0);
    CHECK_CMDS(out, "engage s1 1>2 start; engage s1 2>1 start");
    CHECK(size(r, s) == 2);
    CHECK(r.sessionOf(1) == s && r.sessionOf(2) == s && r.sessionOf(3) == 0);
    CHECK(r.opponentOf(1) == 2 && r.opponentOf(2) == 1 && r.opponentOf(3) == 0);

    Cmds second;
    int t = r.start(list(3, 4), second);
    CHECK(t != s);
    CHECK(r.sessions().size() == 2);
}

static void testStartAgain()
{
    s_test = "start takes fighters out of their spars";
    Registry r;
    Cmds setup;
    r.start(list(1, 2), setup);
    r.start(list(3, 4), setup);

    Cmds out;
    CHECK(r.start(list(1, 3), out) == 3);
    CHECK_CMDS(out,
        "leave s1 1 switched; leave s1 2 session_end; end s1 abandoned 0; "
        "leave s2 3 switched; leave s2 4 session_end; end s2 abandoned 0; "
        "engage s3 1>3 start; engage s3 3>1 start");
    CHECK(r.sessions().size() == 1);
    CHECK(r.sessionOf(2) == 0 && r.sessionOf(4) == 0);

    s_test = "start: the same fighters change nothing";
    Cmds again;
    CHECK(r.together(list(3, 1)));
    CHECK(r.start(list(3, 1), again) == 0);
    CHECK(again.empty());

    s_test = "start: part of a spar splits off";
    Registry q;
    int big = q.start(list(1, 2, 3, 4, 5), setup);
    CHECK(!q.together(list(1, 2)));
    Cmds split;
    int small = q.start(list(1, 2), split);
    CHECK_CMDS(split, "leave s1 1 switched; leave s1 2 switched; "
                      "engage s2 1>2 start; engage s2 2>1 start");
    CHECK(size(q, big) == 3 && size(q, small) == 2);
}

static void testEndAndClear()
{
    s_test = "end and clear";
    Registry r;
    Cmds setup;
    int s = r.start(list(1, 2), setup);

    Cmds out;
    r.end(99, E_OUTSIDER, out);
    r.end(0, E_OUTSIDER, out);
    CHECK(out.empty());
    r.end(s, E_OUTSIDER, out);
    CHECK_CMDS(out, "leave s1 1 session_end; leave s1 2 session_end; end s1 outsider 0");
    CHECK(r.sessions().empty());
    Cmds twice;
    r.end(s, E_OUTSIDER, twice);
    CHECK(twice.empty());

    r.start(list(1, 2), setup);
    r.start(list(3, 4), setup);
    r.clear();
    CHECK(r.sessions().empty());
    CHECK(r.sessionOf(1) == 0 && r.opponentOf(3) == 0);
    CHECK(tick(r, 1000, Views()).empty());
    CHECK(r.start(list(1, 2), setup) > 3); // ids are not reused
}

static void testJoin()
{
    s_test = "join";
    Registry r;
    Cmds setup;
    int s = r.start(list(1, 2), setup);

    Cmds out;
    CHECK(!r.join(3, 4, out)); // target not in a spar
    CHECK(!r.join(1, 1, out));
    CHECK(!r.join(1, 2, out)); // already in that spar
    CHECK(!r.join(0, 1, out));
    CHECK(!r.join(3, 0, out));
    CHECK(out.empty());

    CHECK(r.join(3, 2, out));
    CHECK_CMDS(out, "engage s1 3>2 join");
    CHECK(size(r, s) == 3);
    CHECK(r.opponentOf(3) == 2);
    CHECK(r.opponentOf(1) == 2 && r.opponentOf(2) == 1); // others unchanged
}

static void testSwitch()
{
    s_test = "switch from a pair";
    {
        Registry r;
        Cmds setup;
        r.start(list(1, 2), setup);
        int to = r.start(list(3, 4), setup);
        Cmds out;
        CHECK(r.join(1, 3, out));
        CHECK_CMDS(out,
            "leave s1 1 switched; leave s1 2 session_end; end s1 abandoned 0; "
            "engage s2 1>3 join");
        CHECK(r.sessions().size() == 1);
        CHECK(r.sessionOf(1) == to && r.sessionOf(2) == 0);
        CHECK(size(r, to) == 3);
    }
    s_test = "switch from a group";
    {
        Registry r;
        Cmds setup;
        int from = r.start(list(1, 2), setup);
        r.join(5, 1, setup);
        int to = r.start(list(3, 4), setup);
        Cmds out;
        CHECK(r.join(1, 3, out));
        CHECK_CMDS(out, "leave s1 1 switched; engage s2 1>3 join");
        CHECK(size(r, from) == 2 && size(r, to) == 3);

        // the two left behind get each other
        Views views;
        views[1] = fighting(3);
        views[2] = standing(NO_TARGET);
        views[5] = standing(NO_TARGET);
        views[3] = fighting(4);
        views[4] = fighting(3);
        CHECK_CMDS(tick(r, 100, views), "engage s1 2>5 retarget; engage s1 5>2 retarget");
    }
}

static void downCase(const char* name, const View& v, const char* leaves, const char* ends)
{
    s_test = name;
    Registry r;
    Cmds setup;
    r.start(list(1, 2), setup);
    Views views = healthy(r);
    views[2] = v;
    std::string want = std::string("leave s1 2 ") + leaves + "; leave s1 1 session_end; " + ends;
    CHECK_CMDS(tick(r, 100, views), want);
    CHECK(r.sessions().empty());
}

static void testDrops()
{
    View hurt, passive;
    hurt.hurt = true;
    passive.passive = true;
    downCase("hurt", hurt, "hurt", "end s1 winner 1");
    downCase("passive", passive, "passive", "end s1 abandoned 0");

    View ko, dead, carried, gone;
    ko.ko = true;
    dead.dead = true;
    carried.carried = true;
    gone.gone = true;
    downCase("ko", ko, "ko", "end s1 winner 1");
    downCase("dead", dead, "dead", "end s1 winner 1");
    downCase("carried", carried, "carried", "end s1 winner 1");
    downCase("gone", gone, "gone", "end s1 abandoned 0");

    View all = dead;
    all.ko = all.carried = true;
    downCase("dead before ko", all, "dead", "end s1 winner 1");
    all.gone = true;
    downCase("gone before dead", all, "gone", "end s1 abandoned 0");

    s_test = "missing view is gone";
    {
        Registry r;
        Cmds setup;
        r.start(list(1, 2), setup);
        Views views;
        views[1] = fighting(2);
        CHECK_CMDS(tick(r, 100, views),
            "leave s1 2 gone; leave s1 1 session_end; end s1 abandoned 0");
    }
    s_test = "draw";
    {
        Registry r;
        Cmds setup;
        r.start(list(1, 2), setup);
        Views views;
        views[1] = ko;
        views[2] = ko;
        CHECK_CMDS(tick(r, 100, views), "leave s1 1 ko; leave s1 2 ko; end s1 draw 0");
        CHECK(r.sessions().empty());
    }
    s_test = "group goes on until one is standing";
    {
        Registry r;
        Cmds setup;
        int s = r.start(list(1, 2), setup);
        r.join(3, 1, setup);

        Views views = healthy(r);
        views[2] = ko;
        CHECK_CMDS(tick(r, 100, views), "leave s1 2 ko; engage s1 1>3 retarget");
        CHECK(size(r, s) == 2);

        views = healthy(r);
        views[3] = dead;
        CHECK_CMDS(tick(r, 100, views),
            "leave s1 3 dead; leave s1 1 session_end; end s1 winner 1");
    }
    s_test = "other spars are untouched";
    {
        Registry r;
        Cmds setup;
        r.start(list(1, 2), setup);
        int other = r.start(list(3, 4), setup);
        Views views = healthy(r);
        views[2] = ko;
        tick(r, 100, views);
        CHECK(r.sessions().size() == 1 && size(r, other) == 2);
    }
}

static void testGroup()
{
    s_test = "start with five is paired off";
    Registry r;
    Cmds out;
    int s = r.start(list(1, 2, 3, 4, 5), out);
    CHECK_CMDS(out, "engage s1 1>2 start; engage s1 2>1 start; engage s1 3>1 start; "
                    "engage s1 4>1 start; engage s1 5>1 start");
    CHECK(size(r, s) == 5);

    s_test = "start: nothing to do";
    out.clear();
    CHECK(r.start(list(1, 2, 3, 4, 5), out) == 0);
    CHECK(r.start(list(7, 7), out) == 0);
    CHECK(r.start(std::vector<int>(1, 7), out) == 0);
    CHECK(out.empty());
}

static void testStartNearest()
{
    s_test = "start: everyone on their nearest, not paired off";
    Views views;
    views[1].x = 0;
    views[2].x = 10;
    views[3].x = 11;
    views[4].x = 30;
    Registry r;
    Cmds out;
    r.start(list(1, 2, 3, 4), out, views);
    CHECK_CMDS(out, "engage s1 1>2 start; engage s1 2>3 start; engage s1 3>2 start; "
                    "engage s1 4>3 start");
}

static void testRetarget()
{
    s_test = "retarget: nearest, even if others are on them";
    Registry r;
    Cmds setup;
    int s = r.start(list(1, 2), setup);
    r.join(3, 1, setup);
    r.join(4, 1, setup);

    Views views = healthy(r);
    views[1].ko = true;
    views[2] = standing(NO_TARGET);
    views[3] = standing(NO_TARGET);
    views[4] = standing(NO_TARGET);
    views[2].x = 0;
    views[3].x = 10;
    views[4].x = 3;
    CHECK_CMDS(tick(r, 100, views),
        "leave s1 1 ko; engage s1 2>4 retarget; engage s1 3>4 retarget; "
        "engage s1 4>2 retarget");
    CHECK(size(r, s) == 3);

    s_test = "no target: whoever is nearest now, without orders";
    views.erase(1);
    views[3].x = 1;
    CHECK_CMDS(tick(r, 100, views),
        "engage s1 2>3 nearest; engage s1 3>2 nearest; engage s1 4>3 nearest");
    CHECK_CMDS(tick(r, 100, views), "");

    s_test = "opponent left while on an outsider: no orders against that";
    Registry q;
    q.start(list(1, 2), setup);
    q.join(3, 1, setup);
    Views other = healthy(q);
    other[1].ko = true;
    other[3] = fighting(OUTSIDER);
    CHECK_CMDS(tick(q, 100, other),
        "leave s1 1 ko; engage s1 2>3 retarget; engage s1 3>2 nearest");
}

static void testAdopt()
{
    s_test = "adopt";
    Registry r;
    Cmds setup;
    r.start(list(1, 2), setup);
    r.join(3, 1, setup);

    Views views = healthy(r);
    views[1] = fighting(3);
    CHECK_CMDS(tick(r, 100, views), "engage s1 1>3 adopt");
    CHECK(r.opponentOf(1) == 3);
    CHECK_CMDS(tick(r, 100, views), "");

    s_test = "no adopting of self, outsiders or other spars";
    r.start(list(7, 8), setup);
    views = healthy(r);
    views[1] = fighting(1);
    views[2] = fighting(OUTSIDER);
    views[3] = fighting(7);
    CHECK_CMDS(tick(r, 100, views), "leave s1 2 off_target");
    CHECK(r.opponentOf(1) == 3 && r.opponentOf(3) == 1);
}

// ticks 100 ms at a time with fighter 2 as `v`; returns the tick on which it
// left, or 0 if it was still there after `most`
static int ticksUntilGone(Registry& r, const View& v, int most, std::string* cmds)
{
    for (int i = 1; i <= most; ++i)
    {
        Views views = healthy(r);
        views[2] = v;
        Cmds out = tick(r, 100, views);
        if (r.sessionOf(2) == 0)
        {
            if (cmds)
                *cmds = text(out);
            return i;
        }
    }
    return 0;
}

static void testOutsiderTarget()
{
    Cmds setup;
    std::string cmds;
    s_test = "going for an outsider after fighting drops at once";
    {
        Registry r;
        r.start(list(1, 2), setup);
        tick(r, 100, healthy(r));
        CHECK(ticksUntilGone(r, fighting(OUTSIDER), 99, &cmds) == 1);
        CHECK(cmds == "leave s1 2 off_target; leave s1 1 session_end; end s1 abandoned 0");
    }
    s_test = "an outsider left over from before the spar has the usual time";
    {
        Registry r;
        r.start(list(1, 2), setup);
        CHECK(ticksUntilGone(r, fighting(OUTSIDER), 99, &cmds) == 30);
        CHECK(cmds == "leave s1 2 off_target; leave s1 1 session_end; end s1 abandoned 0");
    }
}

static void testMoveAndHalt()
{
    Cmds setup;
    std::string cmds;
    View moved = fighting(1);
    moved.moveOrdered = true;

    s_test = "a new move order drops at once";
    {
        Registry r;
        r.start(list(1, 2), setup);
        tick(r, 100, healthy(r));
        CHECK(ticksUntilGone(r, moved, 99, &cmds) == 1);
        CHECK(cmds == "leave s1 2 moved; leave s1 1 session_end; end s1 abandoned 0");
    }
    s_test = "a move already under way on entering does not";
    {
        Registry r;
        r.start(list(1, 2), setup);
        Views views = healthy(r);
        views[2] = moved;
        for (int i = 0; i < 20; ++i)
            tick(r, 100, views);
        CHECK(r.sessionOf(2) != 0);
        tick(r, 100, healthy(r));
        CHECK(ticksUntilGone(r, moved, 99, 0) == 1);
    }
    s_test = "halting one of a group";
    {
        Registry r;
        int s = r.start(list(1, 2, 3), setup);
        Cmds out;
        r.quit(std::vector<int>(1, 2), L_HALTED, out);
        CHECK_CMDS(out, "leave s1 2 halted");
        CHECK(size(r, s) == 2);
    }
    s_test = "halting both of a pair leaves no survivor";
    {
        Registry r;
        r.start(list(1, 2), setup);
        Cmds out;
        r.quit(list(1, 2), L_HALTED, out);
        CHECK_CMDS(out, "leave s1 1 halted; leave s1 2 halted; end s1 abandoned 0");
        CHECK(r.sessions().empty());
    }
    s_test = "halting someone who is not sparring";
    {
        Registry r;
        r.start(list(1, 2), setup);
        Cmds out;
        r.quit(std::vector<int>(1, 9), L_HALTED, out);
        CHECK(out.empty() && r.sessions().size() == 1);
    }
}

static void testTiming()
{
    Cmds setup;
    std::string cmds;

    s_test = "never engaging";
    {
        Registry r;
        r.start(list(1, 2), setup);
        CHECK(ticksUntilGone(r, standing(1), 99, &cmds) == 30);
        CHECK(cmds == "leave s1 2 idle; leave s1 1 session_end; end s1 abandoned 0");
    }
    s_test = "stopping has the same time as starting";
    {
        Registry r;
        r.start(list(1, 2), setup);
        tick(r, 100, healthy(r));
        CHECK(ticksUntilGone(r, standing(1), 99, 0) == 30);
    }
    s_test = "in combat with nobody targeted is not fighting";
    {
        Registry r;
        r.start(list(1, 2), setup);
        tick(r, 100, healthy(r));
        CHECK(ticksUntilGone(r, fighting(NO_TARGET), 99, 0) == 30);
    }
    s_test = "a shooter closed on is ordered into melee, and again until it takes";
    {
        Registry r;
        Cmds cmds;
        r.start(list(1, 2), cmds);
        Views views = healthy(r);
        views[2].ranged = true;
        tick(r, 100, views);

        views[2] = standing(1);
        views[2].mustMelee = true;
        CHECK_CMDS(tick(r, 100, views), "engage s1 2>1 melee_switch");
        for (int t = 100; t < r.limits.nudge; t += 100)
            CHECK_CMDS(tick(r, 100, views), "");
        CHECK_CMDS(tick(r, 100, views), "engage s1 2>1 melee_switch");
        views[2] = fighting(1);
        views[2].mustMelee = true;
        CHECK_CMDS(tick(r, r.limits.nudge, views), "");
    }
    s_test = "no melee order without need";
    {
        Registry r;
        Cmds cmds;
        r.start(list(1, 2), cmds);
        Views views = healthy(r);
        views[2] = standing(1);
        CHECK_CMDS(tick(r, 100, views), "");
        // nor for one who has turned on an outsider
        views[2].mustMelee = true;
        views[2].target = OUTSIDER;
        CHECK_CMDS(tick(r, 100, views), "");
    }
    s_test = "the time is adjustable";
    {
        Registry r;
        r.limits.timeout = 10000;
        r.start(list(1, 2), setup);
        Views views = healthy(r);
        views[2] = standing(1);
        CHECK_CMDS(tick(r, 9900, views), "");
        CHECK(r.sessionOf(2) != 0);
        tick(r, 100, views);
        CHECK(r.sessionOf(2) == 0);
    }
    s_test = "a time of zero spares those who are fighting";
    {
        Registry r;
        r.limits.timeout = 0;
        r.start(list(1, 2), setup);
        tick(r, 100, healthy(r));
        tick(r, 100, healthy(r));
        CHECK(r.sessionOf(1) != 0 && r.sessionOf(2) != 0);
        Views views = healthy(r);
        views[2] = standing(1);
        tick(r, 1, views);
        CHECK(r.sessionOf(2) == 0);
    }
    s_test = "the counter resets";
    {
        Registry r;
        r.start(list(1, 2), setup);
        tick(r, 100, healthy(r));
        for (int round = 0; round < 5; ++round)
        {
            CHECK(ticksUntilGone(r, standing(1), 29, 0) == 0);
            tick(r, 100, healthy(r));
        }
        CHECK(r.sessionOf(2) != 0);
    }
    s_test = "no time passes at dt 0";
    {
        Registry r;
        r.start(list(1, 2), setup);
        Views views;
        views[1] = standing(2);
        views[2] = standing(1);
        for (int i = 0; i < 1000; ++i)
            CHECK(tick(r, 0, views).empty());
        CHECK(r.sessions().size() == 1);
    }
    s_test = "a quitter leaves a group running";
    {
        Registry r;
        int s = r.start(list(1, 2), setup);
        r.join(3, 1, setup);
        tick(r, 100, healthy(r));
        CHECK(ticksUntilGone(r, standing(1), 99, &cmds) == 30);
        CHECK(cmds == "leave s" + std::string(1, static_cast<char>('0' + s)) + " 2 idle");
        CHECK(size(r, s) == 2);
    }
}

static void testNudge()
{
    s_test = "nudge";
    Registry r;
    Cmds setup;
    r.start(list(1, 2), setup);
    CHECK(count(setup, C_NUDGE) == 0);
    CHECK(count(tick(r, 500, healthy(r)), C_NUDGE) == 0);
    Cmds out = tick(r, 500, healthy(r));
    CHECK(count(out, C_NUDGE) == 2);
    CHECK(out.size() == 2 && out[0].id == 1 && out[0].other == 2
        && out[1].id == 2 && out[1].other == 1);
    CHECK(count(tick(r, 500, healthy(r)), C_NUDGE) == 0);
    CHECK(count(tick(r, 500, healthy(r)), C_NUDGE) == 2);
}

static void testNames()
{
    s_test = "names";
    CHECK(std::string(leaveName(L_KO)) == "ko");
    CHECK(std::string(leaveName(L_SESSION_END)) == "session_end");
    CHECK(std::string(leaveName(-1)) == "?" && std::string(leaveName(12)) == "?");
    CHECK(std::string(endName(E_WINNER)) == "winner");
    CHECK(std::string(endName(E_OUTSIDER)) == "outsider" && std::string(endName(E_DISABLED)) == "disabled"
        && std::string(endName(5)) == "?");
    CHECK(std::string(engageName(G_START)) == "start");
    CHECK(std::string(engageName(G_ADOPT)) == "adopt" && std::string(engageName(6)) == "?" && std::string(engageName(G_NEAREST)) == "nearest");
}

static void testRetargetKeepsCurrent()
{
    s_test = "retarget keeps the member already being attacked";
    Registry r;
    Cmds out;
    r.start(list(1, 2), out);
    r.join(3, 1, out);
    r.join(4, 1, out);
    Views views = healthy(r);
    views[1].ko = true;
    views[3] = fighting(2);
    Cmds cmds = tick(r, 100, views);
    CHECK(r.opponentOf(3) == 2);
    CHECK(text(cmds).find("engage s1 3>2 adopt") != std::string::npos);
    CHECK(text(cmds).find("engage s1 3>4") == std::string::npos);
}

static void testBothQuit()
{
    s_test = "both give up in one tick: abandoned, not a draw";
    Registry r;
    Cmds out;
    r.start(list(1, 2), out);
    Views views;
    views[1] = standing(NO_TARGET);
    views[2] = standing(NO_TARGET);
    Cmds cmds;
    for (int i = 0; i < 200 && !r.sessions().empty(); ++i)
        cmds = tick(r, 100, views);
    CHECK(r.sessions().empty());
    CHECK(text(cmds).find("end s1 abandoned 0") != std::string::npos);
}

int main()
{
    testStart();
    testStartAgain();
    testEndAndClear();
    testJoin();
    testSwitch();
    testDrops();
    testGroup();
    testStartNearest();
    testRetarget();
    testOutsiderTarget();
    testMoveAndHalt();
    testAdopt();
    testTiming();
    testNudge();
    testRetargetKeepsCurrent();
    testBothQuit();
    testNames();
    std::printf("test_spar: %d checks, %d failures\n", s_checks, s_failures);
    return s_failures ? 1 : 0;
}
