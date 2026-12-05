#include "Game.h"
#include "Config.h"
#include "Lock.h"
#include "Settings.h"
#include "Log.h"
#include "Spar.h"
#include "Speech.h"

#include <kenshi/Animation/AnimationClass.h>
#include <kenshi/Character.h>
#include <kenshi/CharMovement.h>
#include <kenshi/Damages.h>
#include <kenshi/Enums.h>
#include <kenshi/GameWorld.h>
#include <kenshi/Globals.h>
#include <kenshi/MedicalSystem.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/combat/CombatClass.h>
#include <kenshi/combat/RangedCombatClass.h>
#include <kenshi/util/hand.h>
// after Character.h, which these would otherwise clash with. Tasker.h cannot be
// included beside AITaskSystem.h.
class AI; // AI.h uses it before declaring it
// AI.h declares as a class what Character.h defines as an enum
#define CharacterMessage CharacterMessage_unused
#include <kenshi/AI/AI.h>
#undef CharacterMessage
#include <kenshi/AI/AITaskSystem.h>
#include <kenshi/CharBody.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <vector>

namespace
{
    const DWORD RECENT_MS = 3000; // a leaver's late blows are not an outsider's
    const DWORD STATE_MS = 1000;

    // main thread only
    struct Fighter
    {
        Fighter() : c(NULL), ranged(false), turret(false), ordered(false), stumps(0) {}
        hand h;
        Character* c;
        std::string name;
        bool ranged;
        bool turret; // manning one on entering: given no orders
        bool ordered; // still under the order naming one opponent
        int stumps;  // limbs already lost on entering
    };

    struct Outsider
    {
        int session;
        int attacker;
        int victim;
        std::string attackerName;
        std::string via;
    };

    spar::Registry s_registry;
    std::map<int, Fighter> s_fighters;

    std::map<int, std::set<int> > s_entered; // members already set up, by spar
    int s_nextId = 1;
    DWORD s_lastFrame = 0;
    DWORD s_lastState = 0;

    // shared with other threads, guarded by s_mutex
    struct Recent
    {
        int session;
        DWORD when;
    };
    Mutex s_mutex;
    std::map<const Character*, game::Info> s_members;
    std::map<const Character*, Recent> s_recent;
    std::map<const Character*, int> s_ids;
    std::vector<Outsider> s_outsiders;
    std::vector<int> s_halted; // told to halt since the last frame
    std::set<int> s_contact; // ids hit or hitting since their last order
    volatile long s_count = 0;
    volatile DWORD s_lastActive = 0;

    Character* resolve(int id)
    {
        std::map<int, Fighter>::iterator f = s_fighters.find(id);
        if (f == s_fighters.end() || !f->second.h.isValid())
            return NULL;
        Character* c = f->second.h.getCharacter();
        f->second.c = c;
        return c;
    }

    int idFor(Character* c)
    {
        game::Info member;
        if (game::lookup(c, member))
            return member.id;
        std::map<const Character*, int>::const_iterator known = s_ids.find(c);
        if (known != s_ids.end())
        {
            // the address may have been reused by another character
            Fighter& f = s_fighters[known->second];
            if (f.name == c->getName())
                return known->second;
        }
        int id = s_nextId++;
        Fighter& f = s_fighters[id];
        f.h = hand(c);
        f.c = c;
        f.name = c->getName();
        Lock lock(s_mutex);
        s_ids[c] = id;
        return id;
    }

    // copies the registry into the table the hooks read
    void publish()
    {
        std::map<const Character*, game::Info> members;
        const std::vector<spar::Session>& sessions = s_registry.sessions();
        for (size_t i = 0; i < sessions.size(); ++i)
            for (size_t j = 0; j < sessions[i].members.size(); ++j)
            {
                const spar::Member& m = sessions[i].members[j];
                Fighter& f = s_fighters[m.id];
                if (!f.c)
                    continue;
                game::Info info;
                info.id = m.id;
                info.session = sessions[i].id;
                info.opponentId = m.opp;
                info.opponent = s_fighters[m.opp].c;
                info.ranged = f.ranged;
                info.turret = f.turret;
                members[f.c] = info;
            }

        DWORD now = GetTickCount();
        Lock lock(s_mutex);
        for (std::map<const Character*, game::Info>::const_iterator old = s_members.begin();
             old != s_members.end(); ++old)
        {
            std::map<const Character*, game::Info>::const_iterator kept = members.find(old->first);
            if (kept == members.end() || kept->second.session != old->second.session)
            {
                Recent recent = { old->second.session, now };
                s_recent[old->first] = recent;
            }
        }
        s_members.swap(members);
        s_count = static_cast<long>(s_members.size());
        if (s_count)
            s_lastActive = now ? now : 1;
    }

    // true even if the character has since joined another spar
    bool justLeft(const Character* c, int session)
    {
        Lock lock(s_mutex);
        std::map<const Character*, Recent>::const_iterator recent = s_recent.find(c);
        return recent != s_recent.end() && recent->second.session == session
            && GetTickCount() - recent->second.when < RECENT_MS;
    }

    bool hasCrossbow(Character* c)
    {
        return c->getRangedWeapon() != NULL;
    }

    bool shoots(Character* c)
    {
        return hasCrossbow(c) && c->shouldUseRangedWeapons();
    }

    bool hasAmmo(Character* c)
    {
        Crossbow* bow = c->getRangedWeapon();
        return bow != NULL && c->hasAmmoFor(bow);
    }

    bool passive(Character* c)
    {
        return c->getStandingOrder(MessageForB::M_SET_ORDER_PASSIVE);
    }

    bool lost(LimbState state)
    {
        return state == LIMB_STUMP || state == LIMB_CRUSHED;
    }

    int stumps(Character* c)
    {
        // limb states are the four of a humanoid; not asked of animals
        MedicalSystem* medical = c->isAnimal() ? NULL : c->getMedical();
        int count = 0;
        for (int i = 0; medical && i < RobotLimbs::NULL_LIMB; ++i)
            if (lost(medical->getLimbState(static_cast<RobotLimbs::Limb>(i))))
                ++count;
        return count;
    }

    // The worst body part's health as a fraction of its maximum, by the game's
    // own figure, which counts stun damage and splints. A lost limb is left out,
    // or its owner could never spar again.
    float worstPart(Character* c)
    {
        MedicalSystem* medical = c->getMedical();
        bool animal = c->isAnimal() != NULL;
        float worst = 1;
        for (uint32_t i = 0; medical && i < medical->anatomy.size(); ++i)
        {
            MedicalSystem::HealthPartStatus* part = medical->anatomy[i];
            if (!part)
                continue;
            if (!animal
                && (part->whatAmI == MedicalSystem::HealthPartStatus::PART_ARM
                    || part->whatAmI == MedicalSystem::HealthPartStatus::PART_LEG)
                && lost(medical->getLimbState(part->getRobotLimbEnum())))
                continue;
            if (part->derivedFleshHealthPercent < worst)
                worst = part->derivedFleshHealthPercent;
        }
        return worst;
    }

    bool atLimit(float health)
    {
        return g_settings.healthPercent > 0 && health * 100 <= g_settings.healthPercent;
    }

    // at a turret now, as opposed to on the way to one
    bool onTurret(Character* c)
    {
        CharBody* body = c->getBody();
        Tasker* doing = body ? body->getCurrentAction() : NULL;
        if (!doing)
            return false;
        TaskMatch match(doing);
        return match.taskData && match.key() == USE_TURRET;
    }

    AITaskSytem* taskSystem(Character* c)
    {
        AI* ai = c->getAI();
        return ai ? ai->getTaskSystem() : NULL;
    }

    // onTurret has missed a gunner at the start of a spar. These are logged to
    // find something better to go by.
    void turretClues(Character* c, LogLine& line)
    {
        int action = -1, goal = -1;
        CharBody* body = c->getBody();
        if (Tasker* doing = body ? body->getCurrentAction() : NULL)
        {
            TaskMatch match(doing);
            if (match.taskData)
                action = match.key();
        }
        if (AITaskSytem* tasks = taskSystem(c))
        {
            const TaskMatch& match = tasks->getCurrentGoal();
            if (match.taskData)
                goal = match.key();
        }
        line.i("action", action).i("goal", goal)
            .b("turret_hand", c->isUsingTurret.getBuilding() != NULL);
    }

    // orders taken out while a save is written
    struct Held
    {
        Character* who;
        size_t at;
        Tasker* order;
    };
    std::vector<Held> s_held;
    std::set<Character*> s_written;
    bool s_saving = false;
    int s_tempEnemies = 0;

    // the player character that `order`, held by `c`, says to attack, or NULL
    Character* attackedPlayer(Character* c, Tasker* order, TaskType& type)
    {
        if (!order)
            return NULL;
        TaskMatch match(order);
        if (!match.taskData)
            return NULL;
        type = static_cast<TaskType>(match.key());
        switch (type)
        {
        case MELEE_ATTACK:
        case FOCUSED_MELEE_ATTACK:
        case UNPROVOKED_FOCUSED_MELEE_ATTACK:
        case RANGED_ATTACK:
        case RANGED_ATTACK_FOCUSED:
        case RANGED_ATTACK_FOCUSED_UNPROVOKED:
        case STEALTH_KNOCKOUT:
        case STEALTH_KILL:
        case SHOOT_AT_TARGET:
            break;
        default:
            return NULL;
        }
        Character* target = match.subject.getCharacter();
        return target && target != c && target->isPlayerCharacter() ? target : NULL;
    }

    // Who the order naming one opponent is against, if `c` still has one. The
    // base game never lets the player order an attack on their own, so such an
    // order against a player character is one of ours.
    Character* sparOrder(Character* c, TaskType& type)
    {
        AITaskSytem* tasks = taskSystem(c);
        Tasker* first = tasks ? tasks->getFirstOrder() : NULL;
        if (!first)
            return NULL;
        TaskMatch match(first);
        if (!match.taskData)
            return NULL;
        type = static_cast<TaskType>(match.key());
        if (type != FOCUSED_MELEE_ATTACK && type != RANGED_ATTACK_FOCUSED)
            return NULL;
        Character* target = match.subject.getCharacter();
        return target && target->isPlayerCharacter() ? target : NULL;
    }

    // Character::removeJob only searches the job list, so it leaves orders in
    // place. Clearing them is what the game does when a new order is given.
    void dropSparOrder(Character* c)
    {
        TaskType type;
        Character* target = sparOrder(c, type);
        if (!target)
            return;
        sparlog::event(LogLine("trace").s("fn", "drop_order").i("id", game::idOf(c))
            .i("at", game::idOf(target)).i("task", type));
        taskSystem(c)->clearOrders();
    }

    // who they are shooting at. A turret is not known to count as ranged mode.
    Character* rangedAim(Character* c)
    {
        if (c->rangedCombat
            && (c->rangedCombat->isInRangedCombatMode() || onTurret(c)))
            return c->rangedCombat->_getAttackTarget().getCharacter();
        return NULL;
    }

    void enter(int session, int id)
    {
        s_entered[session].insert(id);
        Character* c = resolve(id);
        if (!c)
            return;
        Fighter& f = s_fighters[id];
        f.turret = onTurret(c);
        f.ranged = f.turret || shoots(c);
        f.ordered = false;
        f.stumps = stumps(c);

        LogLine member("member");
        turretClues(c, member);
        sparlog::event(member.i("s", session).i("id", id).s("name", f.name)
            .b("ranged", f.ranged).b("turret", f.turret)
            .b("animal", c->isAnimal() != NULL)
            .b("crossbow", hasCrossbow(c))
            .b("ammo", hasAmmo(c))
            .b("use_ranged", c->shouldUseRangedWeapons())
            .b("ranged_order", c->getStandingOrder(MessageForB::M_SET_ORDER_RANGED))
            .b("hold", c->getStandingOrder(MessageForB::M_SET_ORDER_HOLD))
            .b("passive", passive(c)).f("health", worstPart(c)));
    }

    // logs the start or join, and sets up members not yet seen
    void enterNew(int session)
    {
        const std::vector<spar::Session>& sessions = s_registry.sessions();
        for (size_t i = 0; i < sessions.size(); ++i)
        {
            if (sessions[i].id != session)
                continue;
            const std::vector<spar::Member>& members = sessions[i].members;
            bool isNew = s_entered.find(session) == s_entered.end();
            if (isNew)
            {
                std::vector<int> ids;
                for (size_t j = 0; j < members.size(); ++j)
                    ids.push_back(members[j].id);
                sparlog::event(LogLine("start").i("s", session)
                    .ints("members", &ids[0], static_cast<int>(ids.size())));
            }
            for (size_t j = 0; j < members.size(); ++j)
                if (!s_entered[session].count(members[j].id))
                {
                    if (!isNew)
                        sparlog::event(LogLine("join").i("s", session)
                            .i("id", members[j].id).i("target", members[j].opp));
                    enter(session, members[j].id);
                }
            // one of the people among them may have something to say
            if (isNew)
            {
                std::vector<int> people;
                for (size_t j = 0; j < members.size(); ++j)
                {
                    Character* c = resolve(members[j].id);
                    if (c && !c->isAnimal())
                        people.push_back(members[j].id);
                }
                if (!people.empty())
                {
                    int id = people[sparRandom(static_cast<int>(people.size()))];
                    speak(resolve(id), session, id, SAY_START);
                }
            }
        }
    }

    void engage(int session, int id, int other, int why)
    {
        Character* c = resolve(id);
        Character* o = resolve(other);
        if (why == spar::G_ADOPT || why == spar::G_NEAREST || !c || !o)
        {
            sparlog::event(LogLine("engage").i("s", session).i("id", id).i("opp", other)
                .s("why", spar::engageName(why)).s("how", "none"));
            return;
        }

        Fighter& f = s_fighters[id];
        // they may have been put on a turret since the spar started
        if (!f.turret && onTurret(c))
        {
            f.turret = f.ranged = true;
            publish();
        }
        if (f.turret)
        {
            // any order would take them off it; the ranged hooks do the aiming
            c->rememberCharacter(o, ST_TEMPORARY_ENEMY);
            o->rememberCharacter(c, ST_TEMPORARY_ENEMY);
            sparlog::event(LogLine("engage").i("s", session).i("id", id).i("opp", other)
                .s("why", spar::engageName(why)).s("how", "turret"));
            return;
        }
        // being told of an attacker might take a turret user off their turret
        bool tell = !s_fighters[other].turret;
        f.ranged = shoots(c);
        f.ordered = true;
        {
            Lock lock(s_mutex);
            s_contact.erase(id);
        }
        publish(); // `ranged` is part of the table
        bool ranged = f.ranged && why != spar::G_MELEE;

        c->rememberCharacter(o, ST_TEMPORARY_ENEMY);
        o->rememberCharacter(c, ST_TEMPORARY_ENEMY);
        const char* how;
        if (ranged)
        {
            how = "ranged_order";
            c->removeJob(FOCUSED_MELEE_ATTACK);
            c->removeJob(RANGED_ATTACK_FOCUSED);
            c->addOrder(NULL, RANGED_ATTACK_FOCUSED, o, false, true, c->getPosition());
            c->attackTarget(o);
            if (tell)
                o->attackingYou(c, true, true);
        }
        else
        {
            how = "melee";
            Ogre::Vector3 there = o->getPosition();
            if (CharMovement* movement = c->getMovement())
                movement->setDestination(there, HIGH_PRIORITY, true);
            c->setDestination(there, false);
            c->removeJob(FOCUSED_MELEE_ATTACK);
            c->removeJob(RANGED_ATTACK_FOCUSED);
            c->addOrder(NULL, FOCUSED_MELEE_ATTACK, o, false, true, c->getPosition());
            c->attackTarget(o);
            if (tell)
                o->attackingYou(c, true, true);
            if (CombatClass* combat = c->getCombatClass())
                combat->initCombatMode(hand(o), 0, true);
        }

        CombatClass* combat = c->getCombatClass();
        sparlog::event(LogLine("engage").i("s", session).i("id", id).i("opp", other)
            .s("why", spar::engageName(why)).s("how", how)
            .i("target_now", game::idOf(c->getAttackTarget().getCharacter()))
            .b("cc_after", combat && combat->_isInCombatMode())
            .b("melee_after", c->isInCombatMode(true, false))
            .b("ranged_after", c->isInRangedCombatMode()));
    }

    // whether the player has sent them somewhere
    bool moveOrdered(Character* c)
    {
        CharBody* body = c->getBody();
        Tasker* doing = body ? body->getCurrentAction() : NULL;
        if (!doing)
            return false;
        TaskMatch match(doing);
        return match.taskData && match.key() == MOVE_CUS_ORDERED;
    }

    // Learning whether a stagger costs a fighter their target or combat mode,
    // which would count against them. One record per stagger, followed until
    // they are fighting again.
    const int STAGGER_TAIL_MS = 3000;

    struct Stagger
    {
        Stagger() : active(false), staggering(false), wasFighting(false), session(0),
            ms(0), after(0), had(false), lostCombat(false), lostTarget(false) {}
        bool active;      // a record is open
        bool staggering;  // last frame
        bool wasFighting; // last frame
        int session;
        int ms;           // length of the stagger
        int after;        // time since it ended
        bool had;         // was fighting just before it
        bool lostCombat;
        bool lostTarget;
    };
    std::map<int, Stagger> s_staggers;

    // backMs: from the stagger's end to fighting again, -1 if it did not happen
    void endStagger(int id, int backMs, bool left)
    {
        std::map<int, Stagger>::iterator found = s_staggers.find(id);
        if (found == s_staggers.end() || !found->second.active)
            return;
        Stagger& s = found->second;
        sparlog::event(LogLine("stagger").i("s", s.session).i("id", id).i("ms", s.ms)
            .b("had_fight", s.had).b("lost_combat", s.lostCombat)
            .b("lost_target", s.lostTarget).i("back_ms", backMs).b("left", left));
        s.active = false;
    }

    // true while the stagger animation is playing; only reads it
    bool staggering(Character* c)
    {
        return c && c->animation && c->animation->getCurrentlyStumbleAnim() != NULL;
    }

    void watchStagger(int session, int id, int dt, const spar::View& v)
    {
#if SPAR_TRACE
        Stagger& s = s_staggers[id];
        bool now = staggering(resolve(id));
        bool fighting = v.inCombat && v.target > 0;
        if (now && !s.staggering)
        {
            endStagger(id, -1, false); // one straight after another
            s.active = true;
            s.session = session;
            s.ms = 0;
            s.after = 0;
            s.had = s.wasFighting;
            s.lostCombat = false;
            s.lostTarget = false;
        }
        s.staggering = now;
        s.wasFighting = fighting;
        if (!s.active)
            return;
        s.lostCombat = s.lostCombat || !v.inCombat;
        s.lostTarget = s.lostTarget || v.target <= 0;
        if (now)
            s.ms += dt;
        else if (fighting)
            endStagger(id, s.after, false);
        else if ((s.after += dt) >= STAGGER_TAIL_MS)
            endStagger(id, -1, false);
#endif
    }

    void leave(int session, int id, int why)
    {
        s_entered[session].erase(id);
        std::set<int> others = s_entered[session];
        Character* c = why == spar::L_GONE ? NULL : resolve(id);
        endStagger(id, -1, true);
        s_staggers.erase(id);
        // a fighter who stopped by themselves may be following the player's
        // orders, so only the others are made to stand down. Nor is a move the
        // player has just ordered cancelled because the spar ended with it.
        bool stop = c && !c->isDestroyed() && (why == spar::L_HALTED || (why != spar::L_IDLE
            && why != spar::L_OFFTARGET && why != spar::L_MOVED && !moveOrdered(c)));
        sparlog::event(LogLine("leave").i("s", session).i("id", id)
            .s("why", spar::leaveName(why)).b("stopped", stop));
        if (!c || c->isDestroyed())
            return;
        Fighter& f = s_fighters[id];

        for (std::set<int>::const_iterator i = others.begin(); i != others.end(); ++i)
            if (Character* o = resolve(*i))
            {
                c->clearTempEnemyStatus(o);
                o->clearTempEnemyStatus(c);
            }

        c->removeJob(FOCUSED_MELEE_ATTACK);
        c->removeJob(RANGED_ATTACK_FOCUSED);
        dropSparOrder(c);
        if (stop && onTurret(c))
        {
            // only stop the shooting: they stay on the turret
            if (CombatClass* combat = c->getCombatClass())
                combat->currentTarget = NULL;
            if (c->rangedCombat)
                c->rangedCombat->end();
        }
        else if (stop)
        {
            c->removeJob(MOVE_CUS_ORDERED);
            c->endCombatMode();
            c->attackTarget(NULL);
            if (CharMovement* movement = c->getMovement())
                movement->halt();
            if (CombatClass* combat = c->getCombatClass())
            {
                combat->currentTarget = NULL;
                combat->combatState = COMBAT_FINISHED;
                combat->combatModeActive = false;
            }
            if (c->rangedCombat && c->rangedCombat->isInRangedCombatMode())
                c->rangedCombat->end();
        }

        if (why == spar::L_HURT && !c->isUnconcious() && !c->isDead())
            speak(c, session, id, SAY_YIELD);
    }

    // before anything that starts a timer or lets one run out
    void applyLimits()
    {
        s_registry.limits.timeout = g_settings.timeoutMs;
    }

    void run(const spar::Cmds& commands)
    {
        if (commands.empty())
            return;
        publish();
        for (size_t i = 0; i < commands.size(); ++i)
        {
            const spar::Cmd& cmd = commands[i];
            switch (cmd.type)
            {
            case spar::C_ENGAGE:
                enterNew(cmd.session);
                engage(cmd.session, cmd.id, cmd.other, cmd.why);
                break;
            case spar::C_LEAVE:
                leave(cmd.session, cmd.id, cmd.why);
                break;
            case spar::C_END:
                if (cmd.why == spar::E_WINNER)
                {
                    Character* winner = resolve(cmd.id);
                    if (winner && !winner->isUnconcious() && !winner->isDead())
                        speak(winner, cmd.session, cmd.id, SAY_WIN);
                }
                s_entered.erase(cmd.session);
                sparlog::event(LogLine("end").i("s", cmd.session)
                    .s("why", spar::endName(cmd.why)).i("winner", cmd.id));
                break;
            case spar::C_NUDGE:
            {
                Character* c = resolve(cmd.id);
                Character* o = resolve(cmd.other);
                if (c && o && !s_fighters[cmd.other].turret)
                    o->attackingYou(c, true, true);
                break;
            }
            }
        }
        publish();
    }

    // Once a fighter is in the fight, lets the game choose among the members.
    // NOTE: the removeJob calls do not remove the order itself (see
    // dropSparOrder), which stays until its target is no longer a co-member.
    void releaseOrders()
    {
        std::set<int> contact;
        {
            Lock lock(s_mutex);
            contact = s_contact;
        }
        const std::vector<spar::Session>& sessions = s_registry.sessions();
        for (size_t i = 0; i < sessions.size(); ++i)
            for (size_t j = 0; j < sessions[i].members.size(); ++j)
            {
                const spar::Member& m = sessions[i].members[j];
                Fighter& f = s_fighters[m.id];
                if (!f.ordered || !contact.count(m.id))
                    continue;
                Character* c = resolve(m.id);
                Character* o = resolve(m.opp);
                if (!c || !o)
                    continue;
                f.ordered = false;
                c->removeJob(FOCUSED_MELEE_ATTACK);
                c->removeJob(RANGED_ATTACK_FOCUSED);
                c->attackTarget(o);
                sparlog::event(LogLine("release").i("s", sessions[i].id).i("id", m.id)
                    .i("opp", m.opp)
                    .i("target_now", game::idOf(c->getAttackTarget().getCharacter())));
            }
    }

    // The base game never has one player character attack another, so that only
    // stands between members of the same spar. Anything else is left over from a
    // spar: someone who left it, or still going for someone who did.
    void clearStrayTargets()
    {
        if (s_fighters.empty() || !ou->player) // no spar since loading
            return;
        const lektor<Character*>& squad = ou->player->getAllPlayerCharacters();
        // `currentTarget` is a bare pointer, so it is only compared, not followed
        std::set<const Character*> players;
        for (uint32_t i = 0; i < squad.size(); ++i)
            players.insert(squad[i]);

        for (uint32_t i = 0; i < squad.size(); ++i)
        {
            Character* c = squad[i];
            if (!c || c->isDestroyed())
                continue;
            CombatClass* combat = c->getCombatClass();
            Character* attacking = c->getAttackTarget().getCharacter();
            Character* current = combat ? combat->currentTarget : NULL;
            Character* aimed = rangedAim(c);
            bool badAttacking = attacking != c && players.count(attacking)
                && !game::sameSpar(c, attacking);
            bool badCurrent = current != c && players.count(current)
                && !game::sameSpar(c, current);
            bool badAimed = aimed != c && players.count(aimed)
                && !game::sameSpar(c, aimed);
            TaskType order = FOCUSED_MELEE_ATTACK;
            Character* ordered = sparOrder(c, order);
            bool badOrder = ordered && ordered != c && !game::sameSpar(c, ordered);
            if (!badAttacking && !badCurrent && !badAimed && !badOrder)
                continue;

            // someone still in a spar is turned back to their opponent
            game::Info info;
            Character* next = NULL;
            if (game::lookup(c, info))
            {
                int opponent = s_registry.opponentOf(info.id);
                if (s_registry.sessionOf(opponent) == info.session)
                    next = resolve(opponent);
                s_fighters[info.id].ordered = false;
            }
            sparlog::trace("stray_target/" + c->getName(),
                LogLine("trace").s("fn", "stray_target").i("id", game::idOf(c))
                    .b("attacking", badAttacking).b("current", badCurrent)
                    .b("aimed", badAimed).b("order", badOrder).i("next", game::idOf(next)));

            if (badOrder)
                dropSparOrder(c);
            if (badAttacking)
            {
                c->removeJob(FOCUSED_MELEE_ATTACK);
                c->removeJob(RANGED_ATTACK_FOCUSED);
            }
            // not if they are also fighting someone they may fight
            if ((badAttacking || badCurrent) && !next && (!attacking || badAttacking)
                && !onTurret(c))
                c->endCombatMode();
            if (badCurrent)
                combat->currentTarget = NULL;
            if (badAimed)
                c->rangedCombat->end();
            if (badAttacking)
                c->attackTarget(next);
            // someone still sparring was relying on the order: aim it anew
            if (badOrder && next)
            {
                c->rememberCharacter(next, ST_TEMPORARY_ENEMY);
                next->rememberCharacter(c, ST_TEMPORARY_ENEMY);
                c->addOrder(NULL, order, next, false, true, c->getPosition());
            }
        }
    }

#if SPAR_TRACE
    // How others react to a spar is not understood (one was seen manning a
    // turret to protect allies), so record what everyone around is doing.
    const DWORD WATCH_MS = 10000; // for this long after the last spar
    const DWORD WATCH_EVERY_MS = 500;
    const float WATCH_RADIUS = 600.0f;
    DWORD s_lastWatch = 0;
    Ogre::Vector3 s_watchAt; // where a member last was

    bool sparred(const Character* c)
    {
        return c && game::idOf(c) != 0;
    }

    bool protective(int task)
    {
        return task == PROTECT_ALLIES || task == PROTECT_ALLIES_STAY_IN_TOWN
            || task == PROTECT_OWN_SQUAD || task == PROTECTION
            || task == CHOOSE_ATTACKER_OF_ALLY || task == ATTACK_ATTACKERS_OF
            || task == ATTACK_CHARACTERS_ATTACKER || task == MAN_A_TURRET
            || task == MAN_A_TURRET_ON_BUILDING || task == MAN_A_TURRET_PLAYER_JOB
            || task == USE_TURRET;
    }

    // players are always written; others only if they seem to be reacting
    void watch(Character* c, bool player)
    {
        game::Info info;
        if (!c || c->isDestroyed() || game::lookup(c, info))
            return;

        int goal = -1, action = -1;
        Character* goalAt = NULL;
        Character* actionAt = NULL;
        std::string goalText;
        AI* ai = c->getAI();
        AITaskSytem* tasks = ai ? ai->getTaskSystem() : NULL;
        if (tasks)
        {
            const TaskMatch& match = tasks->getCurrentGoal();
            if (match.taskData)
            {
                goal = match.key();
                goalAt = match.subject.getCharacter();
                goalText = tasks->getCurrentGoalString();
            }
        }
        CharBody* body = c->getBody();
        if (Tasker* doing = body ? body->getCurrentAction() : NULL)
        {
            TaskMatch match(doing);
            if (match.taskData)
            {
                action = match.key();
                actionAt = match.subject.getCharacter();
            }
        }
        Character* attacking = c->getAttackTarget().getCharacter();
        Character* aimed = NULL;
        if (c->rangedCombat && c->rangedCombat->isInRangedCombatMode())
            aimed = c->rangedCombat->_getAttackTarget().getCharacter();
        bool atSparrer = sparred(goalAt) || sparred(actionAt)
            || sparred(attacking) || sparred(aimed);
        if (!player && !atSparrer && !protective(goal) && !protective(action))
            return;

        std::string name = c->getName();
        char state[64];
        std::sprintf(state, "/%d/%d/%d", goal, action, atSparrer ? 1 : 0);
        sparlog::trace("bystander/" + name + state,
            LogLine("trace").s("fn", "bystander").s("name", name).b("player", player)
                .i("goal", goal).s("goal_text", goalText).i("goal_at", game::idOf(goalAt))
                .i("action", action).i("action_at", game::idOf(actionAt))
                .i("attacking", game::idOf(attacking)).i("aimed", game::idOf(aimed))
                .i("passive",
                    c->getStandingOrder(MessageForB::M_SET_ORDER_PASSIVE)));
    }

    void watchBystanders(DWORD now)
    {
        const std::vector<spar::Session>& sessions = s_registry.sessions();
        if (!sessions.empty() && !sessions[0].members.empty())
            if (Character* member = resolve(sessions[0].members[0].id))
                s_watchAt = member->getPosition();
        if (!s_lastActive || now - s_lastActive >= WATCH_MS || !ou->player
            || now - s_lastWatch < WATCH_EVERY_MS)
            return;
        s_lastWatch = now;

        const lektor<Character*>& squad = ou->player->getAllPlayerCharacters();
        for (uint32_t i = 0; i < squad.size(); ++i)
            watch(squad[i], true);

        // kept between calls: the list does not free its storage
        static lektor<RootObject*> nearby;
        nearby.clear();
        ou->getCharactersWithinSphere(nearby, s_watchAt, WATCH_RADIUS, WATCH_RADIUS,
            WATCH_RADIUS, 64, 64, NULL);
        for (uint32_t i = 0; i < nearby.size(); ++i)
        {
            Character* c = static_cast<Character*>(nearby[i]);
            if (c && !c->isPlayerCharacter())
                watch(c, false);
        }
    }
#endif

    int targetOf(Character* c)
    {
        Character* target = c->getAttackTarget().getCharacter();
        if (!target)
            target = rangedAim(c);
        if (!target)
            return spar::NO_TARGET;
        game::Info mine, info;
        bool member = game::lookup(c, mine);
        if (game::lookup(target, info) && member && info.session == mine.session)
            return info.id;
        // someone who has just left or gone down is not an outsider
        if (target->isUnconcious() || target->isDead()
            || (member && justLeft(target, mine.session)))
            return spar::NO_TARGET;
        return spar::OUTSIDER;
    }

    spar::View view(int id)
    {
        spar::View v;
        Character* c = resolve(id);
        if (!c || c->isDestroyed())
        {
            v.gone = true;
            return v;
        }
        v.dead = c->isDead();
        v.ko = c->isUnconcious();
        v.carried = c->isBeingCarried();
        CombatClass* combat = c->getCombatClass();
        v.inCombat = combat && combat->_isInCombatMode();
        v.ranged = c->isInRangedCombatMode();
        v.inCombat = v.inCombat || v.ranged;
        if (!s_fighters[id].turret && onTurret(c))
        {
            s_fighters[id].turret = s_fighters[id].ranged = true;
            publish();
        }
        bool turret = s_fighters[id].turret;
        v.mustMelee = !turret && hasCrossbow(c)
            && (c->_isLiterallyUnderMeleeAttackRightNowForSure
                || !hasAmmo(c) || !c->shouldUseRangedWeapons()) && !moveOrdered(c);
        // manning it is taking part, whether or not there is anyone in its sights
        if (turret && onTurret(c))
            v.inCombat = true;
        else if (turret && v.inCombat) // left it to fight: an ordinary member now
            s_fighters[id].turret = false;
        MedicalSystem* medical = c->getMedical();
        v.dying = medical && medical->isProbablyDying();
        v.passive = passive(c);
        v.health = worstPart(c);
        // a limb can go in one blow, from well above the limit
        v.hurt = atLimit(v.health)
            || (g_settings.healthPercent > 0 && stumps(c) > s_fighters[id].stumps);
        v.target = targetOf(c);
        v.moving = c->getMovementSpeed() > 0.5f;
        v.moveOrdered = moveOrdered(c);
        Ogre::Vector3 at = c->getPosition();
        v.x = at.x;
        v.y = at.y;
        v.z = at.z;
        return v;
    }

    void logStates(const spar::Views& views)
    {
        const std::vector<spar::Session>& sessions = s_registry.sessions();
        for (size_t i = 0; i < sessions.size(); ++i)
            for (size_t j = 0; j < sessions[i].members.size(); ++j)
            {
                const spar::Member& m = sessions[i].members[j];
                Character* c = resolve(m.id);
                spar::Views::const_iterator v = views.find(m.id);
                if (!c || v == views.end())
                    continue;
                CombatClass* combat = c->getCombatClass();
                MedicalSystem* medical = c->getMedical();
                float distance = -1;
                spar::Views::const_iterator o = views.find(m.opp);
                if (o != views.end())
                {
                    float x = v->second.x - o->second.x, y = v->second.y - o->second.y,
                          z = v->second.z - o->second.z;
                    distance = std::sqrt(x * x + y * y + z * z);
                }
                LogLine line("state");
                turretClues(c, line);
                line.i("s", sessions[i].id).i("id", m.id).i("opp", m.opp)
                    .i("target", v->second.target)
                    .b("combat", v->second.inCombat)
                    .b("moving", v->second.moving)
                    .b("must_melee", v->second.mustMelee)
                    .b("turret", onTurret(c))
                    .b("move_ordered", moveOrdered(c))
                    .b("cc", combat && combat->_isInCombatMode())
                    .b("melee", c->isInCombatMode(true, false))
                    .b("ranged_mode", c->isInRangedCombatMode())
                    .b("under_melee", c->_isLiterallyUnderMeleeAttackRightNowForSure)
                    .b("ko", v->second.ko).b("is_down", c->isDown())
                    .b("dying", v->second.dying)
                    .f("blood", medical ? medical->blood : 0)
                    .f("health", v->second.health)
                    .f("dist", distance)
                    .i("cstate", combat ? combat->combatState : -1)
                    .i("current", combat ? game::idOf(combat->currentTarget) : -1)
                    .i("idle_ms", m.idle).b("fought", m.fought);
                if (c->rangedCombat)
                    line.i("rstate", c->rangedCombat->state);
                sparlog::event(line);
            }
    }

    void handleHalts()
    {
        std::vector<int> halted;
        {
            Lock lock(s_mutex);
            halted.swap(s_halted);
        }
        if (halted.empty())
            return;
        spar::Cmds commands;
        s_registry.quit(halted, spar::L_HALTED, commands);
        run(commands);
        publish();
    }

    void handleOutsiders()
    {
        std::vector<Outsider> outsiders;
        {
            Lock lock(s_mutex);
            outsiders.swap(s_outsiders);
        }
        for (size_t i = 0; i < outsiders.size(); ++i)
        {
            const Outsider& o = outsiders[i];
            if (s_registry.sessionOf(o.victim) != o.session)
                continue;
            sparlog::event(LogLine("outsider").i("s", o.session).i("victim", o.victim)
                .i("attacker", o.attacker).s("attacker_name", o.attackerName)
                .s("via", o.via));
            spar::Cmds commands;
            s_registry.end(o.session, spar::E_OUTSIDER, commands);
            run(commands);
        }
    }

    void forget()
    {
        {
            Lock lock(s_mutex);
            s_halted.clear();
        }
        s_registry.clear();
        s_entered.clear();
        s_fighters.clear();
        s_staggers.clear();
        Lock lock(s_mutex);
        s_members.clear();
        s_recent.clear();
        s_ids.clear();
        s_outsiders.clear();
        s_count = 0;
        s_lastActive = 0;
    }
}

namespace game
{
    bool active()
    {
        return s_count != 0;
    }

    bool activeOrRecent()
    {
        return s_count != 0 || (s_lastActive && GetTickCount() - s_lastActive < RECENT_MS);
    }

    bool lookup(const Character* c, Info& out)
    {
        if (!s_count || !c)
            return false;
        Lock lock(s_mutex);
        std::map<const Character*, Info>::const_iterator found = s_members.find(c);
        if (found == s_members.end())
            return false;
        out = found->second;
        return true;
    }

    int recentSession(const Character* c)
    {
        if (!c || !activeOrRecent())
            return 0;
        Lock lock(s_mutex);
        std::map<const Character*, Info>::const_iterator found = s_members.find(c);
        if (found != s_members.end())
            return found->second.session;
        std::map<const Character*, Recent>::const_iterator recent = s_recent.find(c);
        if (recent != s_recent.end() && GetTickCount() - recent->second.when < RECENT_MS)
            return recent->second.session;
        return 0;
    }

    bool sameSpar(const Character* a, const Character* b)
    {
        Info x, y;
        return a != b && lookup(a, x) && lookup(b, y) && x.session == y.session;
    }

    void sparMates(const Character* c, std::vector<Character*>& out)
    {
        out.clear();
        if (!s_count || !c)
            return;
        Lock lock(s_mutex);
        std::map<const Character*, Info>::const_iterator own = s_members.find(c);
        if (own == s_members.end())
            return;
        for (std::map<const Character*, Info>::const_iterator m = s_members.begin();
             m != s_members.end(); ++m)
            if (m->first != c && m->second.session == own->second.session)
                out.push_back(const_cast<Character*>(m->first));
    }

    int idOf(const Character* c)
    {
        if (!c)
            return 0;
        Lock lock(s_mutex);
        std::map<const Character*, int>::const_iterator found = s_ids.find(c);
        return found == s_ids.end() ? 0 : found->second;
    }

    bool leftSpar(const Character* c, const Character* other)
    {
        Info mine;
        return lookup(c, mine) && !sameSpar(c, other) && justLeft(other, mine.session);
    }

    void contact(const Character* c)
    {
        Info info;
        if (!lookup(c, info))
            return;
        Lock lock(s_mutex);
        s_contact.insert(info.id);
    }

    void outsiderAttack(Character* attacker, Character* victim, const char* via)
    {
        Info info;
        if (!attacker || attacker == victim || !lookup(victim, info)
            || recentSession(attacker) == info.session
            || justLeft(attacker, info.session))
            return;
        Outsider o;
        o.session = info.session;
        o.victim = info.id;
        o.attacker = idOf(attacker);
        o.attackerName = attacker->getName();
        o.via = via;
        Lock lock(s_mutex);
        for (size_t i = 0; i < s_outsiders.size(); ++i)
            if (s_outsiders[i].session == o.session)
                return;
        s_outsiders.push_back(o);
    }

    bool eligible(Character* c)
    {
        return c && c->isPlayerCharacter() && !c->isDestroyed()
            && !c->isDead() && !c->isUnconcious() && !c->isBeingCarried()
            && !passive(c) && !atLimit(worstPart(c));
    }

    // could be asked to spar, whether or not they can at the moment
    bool candidate(Character* c)
    {
        return c && c->isPlayerCharacter() && !c->isDestroyed() && !c->isDead();
    }

    // The buttons show even if some cannot take part, so say in the log who was
    // left out of what was pressed.
    void logRefused(Character* c)
    {
        if (!c || eligible(c))
            return;
        const char* why = !candidate(c) ? "not_a_candidate"
            : c->isUnconcious() ? "unconscious"
            : c->isBeingCarried() ? "carried"
            : passive(c) ? "passive" : "health_limit";
        sparlog::event(LogLine("refused").s("name", c->getName()).s("why", why));
    }

    bool offerStart(const std::vector<Character*>& fighters)
    {
        if (!g_settings.enabled)
            return false;
        std::vector<int> ids; // of those already sparring
        size_t count = 0;
        for (size_t i = 0; i < fighters.size(); ++i)
        {
            if (!candidate(fighters[i]))
                continue;
            ++count;
            Info info;
            if (lookup(fighters[i], info))
                ids.push_back(info.id);
        }
        return count >= 2 && !(ids.size() == count && s_registry.together(ids));
    }

    bool canStart(const std::vector<Character*>& fighters)
    {
        if (!g_settings.enabled)
            return false;
        std::vector<int> ids; // of those already sparring
        size_t count = 0;
        for (size_t i = 0; i < fighters.size(); ++i)
        {
            if (!eligible(fighters[i]))
                continue;
            ++count;
            Info info;
            if (lookup(fighters[i], info))
                ids.push_back(info.id);
        }
        return count >= 2 && !(ids.size() == count && s_registry.together(ids));
    }

    void start(const std::vector<Character*>& fighters)
    {
        for (size_t i = 0; i < fighters.size(); ++i)
            logRefused(fighters[i]);
        if (!canStart(fighters))
            return;
        std::vector<int> ids;
        spar::Views views;
        for (size_t i = 0; i < fighters.size(); ++i)
            if (eligible(fighters[i]))
            {
                int id = idFor(fighters[i]);
                ids.push_back(id);
                views[id] = view(id);
            }

        sparlog::event(LogLine("press").s("action", "start")
            .ints("members", &ids[0], static_cast<int>(ids.size()))
            .b("main", sparlog::onMainThread()));
        spar::Cmds commands;
        applyLimits();
        s_registry.start(ids, commands, views);
        run(commands);
    }

    Action action(Character* selected, Character* target)
    {
        if (!g_settings.enabled || selected == target
            || !candidate(selected) || !candidate(target))
            return NOTHING;
        Info s, t;
        if (lookup(target, t))
            return lookup(selected, s) && s.session == t.session ? NOTHING : JOIN;
        return START;
    }

    void press(Character* selected, Character* target)
    {
        Action what = action(selected, target);
        if (what == START)
        {
            std::vector<Character*> pair;
            pair.push_back(selected);
            pair.push_back(target);
            start(pair);
        }
        else if (what == JOIN)
        {
            logRefused(selected);
            logRefused(target);
            if (!eligible(selected) || !eligible(target))
                return;
            int a = idFor(selected);
            int b = idFor(target);
            sparlog::event(LogLine("press").s("action", "join")
                .i("selected", a).i("target", b).b("main", sparlog::onMainThread()));
            spar::Cmds commands;
            applyLimits();
            s_registry.join(a, b, commands);
            run(commands);
        }
    }

    void halted(const std::vector<Character*>& fighters)
    {
        std::vector<int> ids;
        for (size_t i = 0; i < fighters.size(); ++i)
        {
            Info info;
            if (lookup(fighters[i], info))
                ids.push_back(info.id);
        }
        if (ids.empty())
            return;
        sparlog::event(LogLine("halt").ints("members", &ids[0], static_cast<int>(ids.size()))
            .b("main", sparlog::onMainThread()));
        Lock lock(s_mutex);
        s_halted.insert(s_halted.end(), ids.begin(), ids.end());
    }

    void frame(float time)
    {
        DWORD now = GetTickCount();
        DWORD real = s_lastFrame ? now - s_lastFrame : 0;
        s_lastFrame = now;
        if (!ou)
            return;
        handleOutsiders();
        handleHalts(); // while paused too
        clearStrayTargets(); // after a spar has ended too
#if SPAR_TRACE
        watchBystanders(now);
#endif
        if (!active())
            return;
        s_lastActive = now ? now : 1;

        float speed = ou->getFrameSpeedMultiplier();
        bool paused = ou->isPaused();
        sparlog::trace("clock", LogLine("trace").s("fn", "clock").f("arg", time)
            .f("speed", speed).b("paused", paused).i("real_ms", real));
        if (paused)
            return;
        // a hitch must not use up the whole idle limit in one sample
        if (real > 150)
            real = 150;
        if (!(speed > 0))
            speed = 0;
        if (speed > 10)
            speed = 10;
        int dt = static_cast<int>(real * speed);

        spar::Views views;
        const std::vector<spar::Session>& sessions = s_registry.sessions();
        for (size_t i = 0; i < sessions.size(); ++i)
            for (size_t j = 0; j < sessions[i].members.size(); ++j)
            {
                int id = sessions[i].members[j].id;
                spar::View v = view(id);
                views[id] = v;
                watchStagger(sessions[i].id, id, dt, v);
                if (v.gone || v.dead || v.ko || v.carried || v.hurt || v.passive)
                    sparlog::event(LogLine("down").i("s", sessions[i].id).i("id", id)
                        .b("gone", v.gone).b("dead", v.dead).b("ko", v.ko)
                        .b("carried", v.carried).b("dying", v.dying)
                        .b("hurt", v.hurt).b("passive", v.passive).f("health", v.health));
            }

        spar::Cmds commands;
        applyLimits();
        s_registry.tick(dt, views, commands);
        run(commands);
        releaseOrders();
        publish(); // opponents and character addresses may have changed

        if (now - s_lastState >= STATE_MS)
        {
            s_lastState = now;
            logStates(views);
        }
    }

    void disable()
    {
        if (s_fighters.empty()) // no spar since loading
            return;
        spar::Cmds commands;
        while (!s_registry.sessions().empty())
            s_registry.end(s_registry.sessions().front().id, spar::E_DISABLED, commands);
        run(commands);
        if (ou)
            clearStrayTargets();
        forget();
    }

    // The save holds each player character's queue of orders. Orders against
    // another player character are taken out of it, without being deleted, until
    // the save is written. Spars and fighting carry on.
    void beforeSave()
    {
        s_held.clear();
        s_written.clear();
        s_tempEnemies = 0;
        // disabled, and nothing left over from a spar: leave the save alone
        if ((!g_settings.enabled && s_fighters.empty()) || !ou || !ou->player)
            return;
        const lektor<Character*>& squad = ou->player->getAllPlayerCharacters();
        for (uint32_t i = 0; i < squad.size(); ++i)
        {
            Character* c = squad[i];
            if (!c || c->isDestroyed())
                continue;
            // The game refuses to make temporary enemies within a faction, so
            // there should be none to clear. Counted in case that is wrong.
            for (uint32_t j = 0; j < squad.size(); ++j)
                if (j != i && squad[j]
                    && c->getCharacterMemoryTag(squad[j], ST_TEMPORARY_ENEMY))
                    ++s_tempEnemies;
            AITaskSytem* tasks = taskSystem(c);
            if (!tasks)
                continue;
            // from the back, so that the places still to be visited do not move
            for (size_t at = tasks->orders.list.size(); at-- > 0;)
            {
                Tasker* order = tasks->orders.list[at];
                TaskType type = FOCUSED_MELEE_ATTACK;
                Character* target = attackedPlayer(c, order, type);
                if (!target)
                    continue;
                Held held = { c, at, order };
                s_held.push_back(held);
                tasks->orders.list.erase(tasks->orders.list.begin() + at);
                sparlog::event(LogLine("held_order").s("name", c->getName())
                    .s("against", target->getName()).i("task", type)
                    .i("at", static_cast<long>(at)));
            }
        }
        s_saving = true;
    }

    void afterSave()
    {
        std::set<Character*> holders;
        // in reverse: each character's places are refilled from the front
        for (size_t i = s_held.size(); i-- > 0;)
        {
            const Held& held = s_held[i];
            holders.insert(held.who);
            AITaskSytem* tasks = taskSystem(held.who);
            if (tasks)
                tasks->orders.list.insert(tasks->orders.list.begin()
                    + std::min(held.at, tasks->orders.list.size()), held.order);
        }
        if (s_saving)
            sparlog::event(LogLine("save_game")
                .i("spars", static_cast<long>(s_registry.sessions().size()))
                .i("held", static_cast<long>(s_held.size()))
                .i("characters", static_cast<long>(holders.size()))
                .i("written", static_cast<long>(s_written.size()))
                .i("temp_enemies", s_tempEnemies)
                .b("main", sparlog::onMainThread()));
        s_saving = false;
        s_held.clear();
        s_written.clear();
    }

    // The game is writing this character's orders. Checks that this happens
    // while the held ones are out, which the restore depends on.
    void writingOrders(Character* c)
    {
        if (!g_settings.enabled || !c || !c->isPlayerCharacter())
            return;
        if (s_saving)
        {
            for (size_t i = 0; i < s_held.size(); ++i)
                if (s_held[i].who == c)
                    s_written.insert(c);
        }
        AITaskSytem* tasks = taskSystem(c);
        for (size_t at = 0; tasks && at < tasks->orders.list.size(); ++at)
        {
            TaskType type = FOCUSED_MELEE_ATTACK;
            if (attackedPlayer(c, tasks->orders.list[at], type))
                sparlog::event(LogLine("order_written").s("name", c->getName())
                    .i("task", type).b("saving", s_saving));
        }
    }

    void loadingGame()
    {
        sparlog::event(LogLine("load_game").i("spars", static_cast<long>(s_registry.sessions().size()))
            .b("main", sparlog::onMainThread()));
        forget();
    }
}
