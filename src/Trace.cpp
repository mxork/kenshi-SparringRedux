// Ranged targeting, and logging of calls whose behaviour is not yet understood.
// The logging hooks are installed only with SPAR_TRACE.
#include "Config.h"
#include "Game.h"
#include "Hook.h"

#include <kenshi/Character.h>
#include <kenshi/Damages.h>
#include <kenshi/Enums.h>
// GunClass.h uses these without declaring them
class GunClassPersonal;
class GunClassTurret;
class GameData;
#include <kenshi/GunClass.h>
#include <kenshi/combat/CombatClass.h>
#include <kenshi/combat/RangedCombatClass.h>
#include <kenshi/util/YesNoMaybe.h>
#include <kenshi/util/hand.h>

#include <cstdio>
#include <string>

namespace
{
    std::string key(const char* what, int a, int b, int extra = 0)
    {
        char buf[96];
        std::sprintf(buf, "%s/%d/%d/%d", what, a, b, extra);
        return buf;
    }

    // true if `c` is in a spar or has just left one
    bool watched(const Character* c)
    {
        return game::recentSession(c) != 0;
    }

    LogLine line(const char* fn)
    {
        return LogLine("trace").s("fn", fn);
    }

    // ---- ranged targeting ----

    // the opponent, if `self` belongs to a shooter whose targeting we steer
    Character* forced(RangedCombatClass* self)
    {
        game::Info info;
        if (game::lookup(self->me, info) && info.ranged)
            return info.opponent;
        return NULL;
    }

    // The game's choice stands; a steered shooter with nobody, or aiming at
    // someone who has just left the spar, is turned to the opponent.
    Character* steer(RangedCombatClass* self, Character* ours, Character* picked)
    {
        // setTarget may itself ask for a target again
        static __declspec(thread) bool steering = false;
        if (!ours)
            return picked;
        if (picked && !game::leftSpar(self->me, picked))
            return picked;
        Character* current = self->currentTarget.getCharacter();
        if (current && !game::leftSpar(self->me, current))
            return current;
        if (!steering)
        {
            steering = true;
            self->setTarget(ours);
            steering = false;
        }
        return ours;
    }

    Character* (*reassess_orig)(RangedCombatClass*, const hand&, const hand&);
    Character* reassess_hook(RangedCombatClass* self, const hand& designated, const hand& suggested)
    {
        Character* result = reassess_orig(self, designated, suggested);
        Character* ours = forced(self);
        if (watched(self->me))
        {
            int me = game::idOf(self->me), picked = game::idOf(result);
            sparlog::trace(key("reassess", me, picked, result != NULL),
                line("reAssessTargeting").i("id", me).i("picked", picked)
                    .b("picked_any", result != NULL).b("forced", ours != NULL));
        }
        return steer(self, ours, result);
    }

    Character* (*chooseNew_orig)(RangedCombatClass*, Character*);
    Character* chooseNew_hook(RangedCombatClass* self, Character* old)
    {
        Character* result = chooseNew_orig(self, old);
        Character* ours = forced(self);
        if (watched(self->me))
        {
            int me = game::idOf(self->me), picked = game::idOf(result);
            sparlog::trace(key("chooseNew", me, picked, result != NULL),
                line("chooseNewTarget").i("id", me).i("old", game::idOf(old))
                    .i("picked", picked).b("picked_any", result != NULL)
                    .b("forced", ours != NULL));
        }
        return steer(self, ours, result);
    }

    void (*setTarget_orig)(RangedCombatClass*, Character*);
    void setTarget_hook(RangedCombatClass* self, Character* target)
    {
        if (watched(self->me))
        {
            int me = game::idOf(self->me), them = game::idOf(target);
            sparlog::trace(key("setTarget", me, them, target != NULL),
                line("setTarget").i("id", me).i("target", them).b("any", target != NULL)
                    .i("state", self->state));
        }
        setTarget_orig(self, target);
    }

    // returns a class by value, so a second argument points at the result
    YesNoMaybe* (*takeShot_orig)(RangedCombatClass*, YesNoMaybe*, Character*);
    YesNoMaybe* takeShot_hook(RangedCombatClass* self, YesNoMaybe* out, Character* target)
    {
        YesNoMaybe* result = takeShot_orig(self, out, target);
        if (watched(self->me))
        {
            int me = game::idOf(self->me), them = game::idOf(target);
            sparlog::trace(key("takeShot", me, them, out->key),
                line("takeTheShotCheck").i("id", me).i("target", them).i("answer", out->key));
        }
        return result;
    }

    void (*updateT_orig)(RangedCombatClass*, float, const hand&, const hand&);
    void updateT_hook(RangedCombatClass* self, float frameTime, const hand& designated,
        const hand& suggested)
    {
        updateT_orig(self, frameTime, designated, suggested);
        if (watched(self->me))
        {
            int me = game::idOf(self->me);
            int current = game::idOf(self->currentTarget.getCharacter());
            sparlog::trace(key("updateT", me, current, self->state * 2 + self->combatMode),
                line("rangedUpdate").i("id", me).i("current", current)
                    .i("state", self->state).b("combat_mode", self->combatMode));
        }
    }

    void (*shoot_orig)(GunClass*, Character*, RootObject*, StatsEnumerated, const Ogre::Vector3&);
    void shoot_hook(GunClass* self, Character* me, RootObject* target, StatsEnumerated stat,
        const Ogre::Vector3& aim)
    {
        if (me && watched(me))
        {
            int shooter = game::idOf(me);
            int at = game::idOf(static_cast<Character*>(target)); // compared only
            sparlog::event(LogLine("shoot").i("s", game::recentSession(me))
                .i("a", shooter).i("target", at).b("any", target != NULL));
        }
        shoot_orig(self, me, target, stat, aim);
    }

    // ---- melee and orders ----

    void (*attackTarget_orig)(Character*, Character*);
    void attackTarget_hook(Character* self, Character* who)
    {
        if (watched(self))
        {
            int me = game::idOf(self), them = game::idOf(who);
            sparlog::trace(key("attackTarget", me, them, who != NULL),
                line("attackTarget").i("id", me).i("target", them).b("any", who != NULL));
        }
        attackTarget_orig(self, who);
    }

    void (*endCombat_orig)(Character*);
    void endCombat_hook(Character* self)
    {
        if (watched(self))
            sparlog::trace(key("endCombatMode", game::idOf(self), 0),
                line("endCombatMode").i("id", game::idOf(self)));
        endCombat_orig(self);
    }

    bool (*initCombat_orig)(CombatClassAI*, const hand&, int, bool);
    bool initCombat_hook(CombatClassAI* self, const hand& subject, int end, bool focused)
    {
        bool result = initCombat_orig(self, subject, end, focused);
        if (self->me && watched(self->me))
        {
            hand copy(subject);
            int me = game::idOf(self->me), them = game::idOf(copy.getCharacter());
            sparlog::trace(key("initCombatMode", me, them, result),
                line("initCombatMode").i("id", me).i("target", them).i("end", end)
                    .b("focused", focused).b("result", result));
        }
        return result;
    }

    HitMaterialType (*youAreHit_orig)(CombatClass*, CutDirection, Damages&, Character*);
    HitMaterialType youAreHit_hook(CombatClass* self, CutDirection direction, Damages& damage,
        Character* who)
    {
        float before = damage.total();
        HitMaterialType result = youAreHit_orig(self, direction, damage, who);
        if (self->me && who && (watched(self->me) || watched(who)))
        {
            int me = game::idOf(self->me), them = game::idOf(who);
            sparlog::trace(key("iHitYouAreYouHit", me, them, result),
                line("iHitYouAreYouHit").i("self", me).i("who", them)
                    .f("damage", before).f("damage_after", damage.total()).i("result", result));
        }
        return result;
    }
}

void installTrace()
{
    installHook("RangedCombatClass::reAssessTargeting",
        &RangedCombatClass::reAssessTargeting, reassess_hook, &reassess_orig);
    installHook("RangedCombatClass::chooseNewTarget",
        &RangedCombatClass::chooseNewTarget, chooseNew_hook, &chooseNew_orig);
#if SPAR_TRACE
    installHook("RangedCombatClass::setTarget",
        &RangedCombatClass::setTarget, setTarget_hook, &setTarget_orig);
    installHook("RangedCombatClass::takeTheShotCheck",
        &RangedCombatClass::takeTheShotCheck, takeShot_hook, &takeShot_orig);
    installHook("RangedCombatClass::updateT",
        &RangedCombatClass::updateT, updateT_hook, &updateT_orig);
    installHook("GunClass::shoot", &GunClass::shoot, shoot_hook, &shoot_orig);
    installHook("Character::attackTarget",
        &Character::attackTarget, attackTarget_hook, &attackTarget_orig);
    installHook("Character::endCombatMode",
        &Character::endCombatMode, endCombat_hook, &endCombat_orig);
    installHook("CombatClassAI::initCombatMode",
        &CombatClassAI::_NV_initCombatMode, initCombat_hook, &initCombat_orig);
    installHook("CombatClass::_iHitYouAreYouHit",
        &CombatClass::_iHitYouAreYouHit, youAreHit_hook, &youAreHit_orig);
#endif
}
