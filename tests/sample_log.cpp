// Prints a stage 3 session as the plugin would log it, for check_log.py to read.
// Event names, field names and order follow src/Game.cpp, Hooks.cpp, Trace.cpp,
// Ui.cpp and Plugin.cpp; keep them in step.
#include "../src/LogLine.h"

#include <cstdio>

static long s_n = 0;
static long s_t = 0;

static void put(const LogLine& line)
{
    s_t += 3;
    std::printf("12.345 %s\n", line.str(++s_n, s_t).c_str());
}

static void wait(long ms) { s_t += ms; }

static void member(int s, int id, const char* name, bool ranged)
{
    put(LogLine("member").i("s", s).i("id", id).s("name", name).b("ranged", ranged)
        .b("crossbow", ranged).b("use_ranged", ranged).b("ranged_order", ranged)
        .b("hold", false).b("passive", false).f("health", 1));
}

static void engage(int s, int id, int opp, const char* why, const char* how)
{
    put(LogLine("engage").i("s", s).i("id", id).i("opp", opp).s("why", why).s("how", how)
        .i("target_now", opp).b("cc_after", true).b("melee_after", true)
        .b("ranged_after", false));
}

static void state(int s, int id, int opp, bool dying, float blood)
{
    put(LogLine("state").i("s", s).i("id", id).i("opp", opp).i("target", opp)
        .b("combat", true).b("cc", true).b("melee", true).b("ranged_mode", false)
        .b("ko", false).b("is_down", false).b("dying", dying).f("blood", blood)
        .f("dist", 14.5).i("cstate", 2).i("current", opp).i("idle_ms", 0)
        .i("off_ms", 0).i("grace_ms", 0));
}

static void down(int s, int id, bool ko, bool dead)
{
    put(LogLine("down").i("s", s).i("id", id).b("gone", false).b("dead", dead)
        .b("ko", ko).b("carried", false).b("dying", false));
}

static void leave(int s, int id, const char* why)
{
    put(LogLine("leave").i("s", s).i("id", id).s("why", why).b("stopped", true));
    put(LogLine("trace").s("fn", "endCombatMode").i("id", id).i("missed", 0).b("main", true));
}

static void end(int s, const char* why, int winner)
{
    put(LogLine("end").i("s", s).s("why", why).i("winner", winner));
}

static void hit(int s, int a, int v, float damage)
{
    put(LogLine("hit").i("s", s).s("kind", "melee").i("a", a).i("v", v)
        .f("before", damage).f("after", damage * 0.5f));
}

static void press(const char* action, int selected, int target)
{
    int both[2] = { selected, target };
    LogLine line("press");
    line.s("action", action);
    if (std::string(action) == "start")
        line.ints("members", both, 2);
    else
        line.i("selected", selected).i("target", target);
    put(line.b("main", true));
}

int main()
{
    put(LogLine("load").s("version", "0.1").i("stage", 3).i("trace", 1)
        .i("ranged_engage", 1).i("ranged_force", 1).i("outsider_ends", 1)
        .f("damage_mult", 0.5));
    put(LogLine("hook").s("name", "Character::update").b("ok", true));
    put(LogLine("hook").s("name", "GameWorld::mainLoop").b("ok", true));
    put(LogLine("loaded"));
    wait(30000);
    put(LogLine("button_created").b("chinese", false));

    // spar 1: a pair, a third joins with a crossbow, free-for-all to a winner
    press("start", 1, 2);
    const int pair[2] = { 1, 2 };
    put(LogLine("start").i("s", 1).ints("members", pair, 2));
    member(1, 1, "A \"quoted\" name\\", false);
    member(1, 2, "Beep", false);
    engage(1, 1, 2, "start", "melee");
    engage(1, 2, 1, "start", "melee");
    wait(2000);
    state(1, 1, 2, false, 75);
    state(1, 2, 1, false, 75);
    hit(1, 1, 2, 23.7f);
    hit(1, 2, 1, 0.333f);

    press("join", 3, 1);
    put(LogLine("join").i("s", 1).i("id", 3).i("target", 1));
    member(1, 3, "Izumi", true);
    put(LogLine("engage").i("s", 1).i("id", 3).i("opp", 1).s("why", "join")
        .s("how", "ranged_order").i("target_now", 1).b("cc_after", false)
        .b("melee_after", false).b("ranged_after", true));
    wait(1500);
    put(LogLine("shoot").i("s", 1).i("a", 3).i("target", 1).b("any", true));
    put(LogLine("shot").i("a", 3).i("v", 1).i("s", 1).b("same", true)
        .b("on_purpose", true).b("main", false));
    put(LogLine("bolt").i("s", 1).i("a", 3).i("v", 1).b("same", true)
        .b("owner_from_shot", true).b("attacker_is_shooter", true)
        .f("before", 41.25).f("after", 20.625).f("blood_before", 75).f("blood", 68)
        .i("area", 1).b("dying", false).b("dead", false).b("severed", false));
    // a stray bolt into another member
    put(LogLine("shot").i("a", 3).i("v", 2).i("s", 1).b("same", true)
        .b("on_purpose", false).b("main", false));
    wait(1000);
    state(1, 1, 2, true, 20);
    engage(1, 3, 2, "adopt", "none");

    wait(5000);
    down(1, 2, true, false);
    leave(1, 2, "ko");
    engage(1, 1, 3, "retarget", "melee");
    // the loser's last bolt lands after it has left
    put(LogLine("shoot").i("s", 1).i("a", 2).i("target", 1).b("any", true));
    wait(5000);
    down(1, 3, true, false);
    leave(1, 3, "ko");
    leave(1, 1, "session_end");
    end(1, "winner", 1);
    put(LogLine("bolt").i("s", 0).i("a", 3).i("v", 1).b("same", false)
        .b("owner_from_shot", true).b("attacker_is_shooter", true)
        .f("before", 30).f("after", 30).f("blood_before", 75).f("blood", 66)
        .i("area", 2).b("dying", false).b("dead", false).b("severed", false));

    // spar 2: ended by an outsider
    wait(10000);
    press("start", 1, 2);
    put(LogLine("start").i("s", 2).ints("members", pair, 2));
    member(2, 1, "A \"quoted\" name\\", false);
    member(2, 2, "Beep", false);
    engage(2, 1, 2, "start", "melee");
    engage(2, 2, 1, "start", "melee");
    wait(2000);
    state(2, 1, 2, false, 75);
    state(2, 2, 1, false, 75);
    put(LogLine("outsider").i("s", 2).i("victim", 2).i("attacker", 0)
        .s("attacker_name", "Hungry Bandit").s("via", "attacking_you"));
    leave(2, 1, "session_end");
    leave(2, 2, "session_end");
    end(2, "outsider", 0);

    // spar 3: a save is loaded in the middle of it
    wait(10000);
    press("start", 4, 5);
    const int others[2] = { 4, 5 };
    put(LogLine("start").i("s", 3).ints("members", others, 2));
    member(3, 4, "Ruka", false);
    member(3, 5, "Burn", false);
    engage(3, 4, 5, "start", "melee");
    engage(3, 5, 4, "start", "melee");
    wait(2000);
    state(3, 4, 5, false, 75);
    state(3, 5, 4, false, 75);
    put(LogLine("load_game").i("spars", 1).b("main", true));

    // spar 4: the same characters again, with new ids; one is unloaded
    wait(20000);
    const int fresh[2] = { 6, 7 };
    press("start", 6, 7);
    put(LogLine("start").i("s", 4).ints("members", fresh, 2));
    member(4, 6, "Ruka", false);
    member(4, 7, "Burn", false);
    engage(4, 6, 7, "start", "melee");
    engage(4, 7, 6, "start", "melee");
    wait(2000);
    state(4, 6, 7, false, 75);
    state(4, 7, 6, false, 75);
    put(LogLine("down").i("s", 4).i("id", 7).b("gone", true).b("dead", false)
        .b("ko", false).b("carried", false).b("dying", false));
    leave(4, 7, "gone");
    leave(4, 6, "session_end");
    end(4, "abandoned", 0);
    return 0;
}
