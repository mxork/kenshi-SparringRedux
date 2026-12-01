// The hooks that change how the game treats spar members.
#include "Config.h"
#include "Game.h"
#include "Hook.h"
#include "Lock.h"
#include "Settings.h"

#include <kenshi/BountyManager.h>
#include <kenshi/Character.h>
#include <kenshi/Damages.h>
#include <kenshi/Enums.h>
#include <kenshi/Faction.h>
#include <kenshi/FactionRelations.h>
#include <kenshi/GameWorld.h>
#include <kenshi/Gear.h>
#include <kenshi/MedicalSystem.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/SaveManager.h>
#include <kenshi/combat/CombatClass.h>
// after Character.h
#include <kenshi/AI/AITaskSystem.h>

#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace
{
    std::string key(const char* what, int a, int b, int extra = 0)
    {
        char buf[96];
        std::sprintf(buf, "%s/%d/%d/%d", what, a, b, extra);
        return buf;
    }

    // The game's choice of target stands, even an outsider (which drops the
    // fighter). Only a member with no target, or one who has just left the spar,
    // is given the opponent: the game's last member target, or else the nearest.
    void holdTarget(Character* c, CombatClass* combat, const char* where)
    {
        game::Info info;
        if (!combat || !game::lookup(c, info) || !info.opponent || info.turret)
            return;
        // leave shooters to the ranged code
        if (info.ranged && c->isInRangedCombatMode())
            return;
        if (combat->currentTarget && !game::leftSpar(c, combat->currentTarget))
            return;
        Character* attacking = c->getAttackTarget().getCharacter();
        if (attacking && !game::sameSpar(c, attacking) && !game::leftSpar(c, attacking)
            && !attacking->isUnconcious() && !attacking->isDead())
            return;
        if (combat->currentTarget != info.opponent)
        {
            int current = game::idOf(combat->currentTarget);
            sparlog::trace(key(where, info.id, current),
                LogLine("trace").s("fn", where).i("id", info.id).i("opp", info.opponentId)
                    .i("current", current).b("had", combat->currentTarget != NULL));
            combat->currentTarget = info.opponent;
        }
    }

    // The game keeps a flag for "someone is on me in melee", which is what makes
    // a shooter put the crossbow away. It only considers other factions, so a
    // squadmate never sets it. Apply the same test to spar members.
    const float MELEE_THREAT_RANGE = 40; // the game's own limit

    void (*meleeFlag_orig)(Character*);
    void meleeFlag_hook(Character* self)
    {
        meleeFlag_orig(self);
        game::Info info;
        if (self->_isLiterallyUnderMeleeAttackRightNowForSure || !game::lookup(self, info)
            || info.turret) // they are to stay where they are
            return;
        std::vector<Character*> mates;
        game::sparMates(self, mates);
        for (size_t i = 0; i < mates.size(); ++i)
        {
            Character* o = mates[i];
            if (!o->areYouGonnaGetMe(self) || o->isRagdoll() || o->inSomething
                || o->isCurrentlyGettingUp || o->_isBeingCarried
                || o->getPosition().squaredDistance(self->getPosition())
                    >= MELEE_THREAT_RANGE * MELEE_THREAT_RANGE)
                continue;
            self->_isLiterallyUnderMeleeAttackRightNowForSure = true;
            int by = game::idOf(o);
            sparlog::trace(key("underMelee", info.id, by),
                LogLine("trace").s("fn", "underMelee").i("id", info.id).i("by", by)
                    .b("ranged_mode", self->isInRangedCombatMode()));
            return;
        }
    }

    void (*characterUpdate_orig)(Character*);
    void characterUpdate_hook(Character* self)
    {
        characterUpdate_orig(self);
        if (game::active())
            holdTarget(self, self->getCombatClass(), "retarget_update");
    }

    void (*combatUpdate_orig)(CombatClassAI*, float);
    void combatUpdate_hook(CombatClassAI* self, float frameTime)
    {
        if (game::active() && self->me)
            holdTarget(self->me, self, "retarget_combat_ai");
        combatUpdate_orig(self, frameTime);
    }

    // ---- damage ----

    HitMaterialType (*meleeHit_orig)(Character*, CutDirection, Damages&, Character*,
        CombatTechniqueData*, int);
    HitMaterialType meleeHit_hook(Character* self, CutDirection direction, Damages& damage,
        Character* who, CombatTechniqueData* attack, int comboId)
    {
        game::Info victim;
        if (who && game::lookup(self, victim))
        {
            if (game::sameSpar(who, self))
            {
                game::contact(self);
                game::contact(who);
                float before = damage.total();
                damage.multiply(damageMultiplier());
                sparlog::event(LogLine("hit").i("s", victim.session).s("kind", "melee")
                    .i("a", game::idOf(who)).i("v", victim.id)
                    .f("before", before).f("after", damage.total()));
            }
            else
                game::outsiderAttack(who, self, "melee_hit");
        }
        return meleeHit_orig(self, direction, damage, who, attack, comboId);
    }

    // a bolt's attacker is only known for certain from iShotYou
    Mutex s_boltMutex;
    std::map<const Harpoon*, Character*> s_boltOwner;

    bool (*shotYou_orig)(Character*, Character*, Harpoon*, bool);
    bool shotYou_hook(Character* self, Character* attacker, Harpoon* harpoon, bool onPurpose)
    {
        if (game::activeOrRecent())
        {
            {
                Lock lock(s_boltMutex);
                if (s_boltOwner.size() > 256)
                    s_boltOwner.clear();
                s_boltOwner[harpoon] = attacker;
            }
            int victim = game::idOf(self), shooter = game::idOf(attacker);
            if (game::recentSession(self) || game::recentSession(attacker))
                sparlog::event(LogLine("shot").i("a", shooter).i("v", victim)
                    .i("s", game::recentSession(self))
                    .b("same", game::sameSpar(self, attacker)).b("on_purpose", onPurpose)
                    .b("main", sparlog::onMainThread()));
            if (game::sameSpar(self, attacker))
            {
                game::contact(self);
                game::contact(attacker);
            }
            if (onPurpose)
                game::outsiderAttack(attacker, self, "shot");
        }
        bool result = shotYou_orig(self, attacker, harpoon, onPurpose);
        return result;
    }

    GameData* (*wound_orig)(MedicalSystem*, bool, CutDirection, Damages&, int&, RootObject*,
        AttackDirection::Enum&, Harpoon*);
    GameData* wound_hook(MedicalSystem* self, bool lowBlow, CutDirection area, Damages& damage,
        int& material, RootObject* attacker, AttackDirection::Enum& direction, Harpoon* harpoon)
    {
        Character* victim = self->me;
        game::Info info;
        if (!harpoon || !victim || !game::activeOrRecent())
            return wound_orig(self, lowBlow, area, damage, material, attacker, direction, harpoon);

        Character* shooter = NULL;
        bool fromHit = false;
        {
            Lock lock(s_boltMutex);
            std::map<const Harpoon*, Character*>::const_iterator owner = s_boltOwner.find(harpoon);
            if (owner != s_boltOwner.end())
            {
                shooter = owner->second;
                fromHit = true;
            }
        }
        // the attacker argument may be the shooter itself; compare, don't cast
        if (!shooter && game::idOf(static_cast<Character*>(attacker)))
            shooter = static_cast<Character*>(attacker);

        bool member = game::lookup(victim, info);
        bool involved = member || game::recentSession(shooter) != 0;
        bool same = shooter && member && game::sameSpar(shooter, victim);
        float before = damage.total();
        float blood = self->blood;
        if (same)
            damage.multiply(damageMultiplier());
        float after = damage.total();
        GameData* result = wound_orig(self, lowBlow, area, damage, material, attacker,
            direction, harpoon);
        if (involved)
        {
            sparlog::event(LogLine("bolt").i("s", info.session).i("a", game::idOf(shooter))
                .i("v", game::idOf(victim)).b("same", same).b("owner_from_shot", fromHit)
                .b("attacker_is_shooter", shooter && static_cast<RootObject*>(shooter) == attacker)
                .f("before", before).f("after", after)
                .f("blood_before", blood).f("blood", self->blood)
                .i("area", area).b("dying", self->isProbablyDying())
                .b("dead", self->dead).b("severed", self->hasFreshlySeveredALimb()));
        }
        return result;
    }

    // ---- who counts as friend or foe ----

    // Spar members fight each other and everyone else leaves them to it, whatever
    // their faction. The exception is someone who already had a reason to attack a
    // member: without it a spar would be a shield against enemies and the law.
    enum Relation { OTHER, SPARRING, ONLOOKER, BYSTANDER };

    bool hostile(const Character* outsider, const Character* member)
    {
        Faction* theirs = outsider->getFaction();
        Faction* ours = member->getFaction();
        if (!theirs || !ours || theirs == ours)
            return false;
        if (theirs->relations && theirs->relations->isEnemy(ours))
            return true;
        if (ours->relations && ours->relations->isEnemy(theirs))
            return true;
        return const_cast<Character*>(member)->crimes.getActualBounty(theirs) > 0;
    }

    // ONLOOKER is the player's own side, BYSTANDER anyone else who stays out
    Relation relation(const Character* a, const Character* b, int& idA, int& idB)
    {
        if (!game::active() || !a || !b)
            return OTHER;
        game::Info x, y;
        bool inX = game::lookup(a, x), inY = game::lookup(b, y);
        if (!inX && !inY)
            return OTHER;
        idA = inX ? x.id : 0;
        idB = inY ? y.id : 0;
        if (inX && inY && x.session == y.session)
            return SPARRING;
        if (a->isPlayerCharacter() && b->isPlayerCharacter())
            return ONLOOKER;
        if (inX && inY)
            return BYSTANDER;
        return hostile(inX ? b : a, inX ? a : b) ? OTHER : BYSTANDER;
    }

    bool answer(const char* fn, int a, int b, Relation r, bool original, bool result)
    {
        sparlog::trace(key(fn, a, b, original * 2 + result),
            LogLine("trace").s("fn", fn).i("a", a).i("b", b).i("relation", r)
                .b("orig", original).b("result", result));
        return result;
    }

    bool (*isEnemy_orig)(Character*, Character*, bool);
    bool isEnemy_hook(Character* self, Character* who, bool disguises)
    {
        int a = 0, b = 0;
        Relation r = relation(self, who, a, b);
        bool original = isEnemy_orig(self, who, disguises);
        if (r == OTHER)
            return original;
        return answer("isEnemy", a, b, r, original, r == SPARRING);
    }

    bool (*isAlly_orig)(Character*, Character*, bool);
    bool isAlly_hook(Character* self, Character* who, bool disguises)
    {
        int a = 0, b = 0;
        Relation r = relation(self, who, a, b);
        bool original = isAlly_orig(self, who, disguises);
        if (r == OTHER)
            return original;
        return answer("isAlly", a, b, r, original, r == BYSTANDER ? original : r == ONLOOKER);
    }

    bool (*shouldntAggravate_orig)(Character*, Character*);
    bool shouldntAggravate_hook(Character* self, Character* target)
    {
        int a = 0, b = 0;
        Relation r = relation(self, target, a, b);
        bool original = shouldntAggravate_orig(self, target);
        if (r == OTHER)
            return original;
        return answer("shouldntAggravate", a, b, r, original, r != SPARRING);
    }

    bool (*fightingAlly_orig)(CombatClass*, Character*);
    bool fightingAlly_hook(CombatClass* self, Character* who)
    {
        int a = 0, b = 0;
        Relation r = relation(self->me, who, a, b);
        bool original = fightingAlly_orig(self, who);
        if (r == OTHER)
            return original;
        // what a member is doing is sparring, not an attack to step into
        return answer("fightingAlly", a, b, r, original, r == SPARRING || b ? false : original);
    }

    // The game asks this of each ally or squadmate when someone looks for a
    // fight to help with ("Protect allies", manning a turret). A sparrer wants
    // no help. An attack from outside ends the spar, and the answer is then the
    // game's own again.
    float (*needsHelp_orig)(CombatClass*);
    float needsHelp_hook(CombatClass* self)
    {
        float original = needsHelp_orig(self);
        game::Info info;
        if (original <= 0 || !game::active() || !self->me || !game::lookup(self->me, info))
            return original;
        sparlog::trace(key("needsHelp", info.id, 0),
            LogLine("trace").s("fn", "needsHelp_denied").i("id", info.id).f("orig", original));
        return 0;
    }

    // sparring must not sour the squad's relations with itself
    typedef void (*RelationsEvent)(FactionRelations*, Faction*, FactionRelations::FactionEvent, float);
    typedef void (*RelationsAmount)(FactionRelations*, Faction*, float, float);

    RelationsEvent relationsEvent_orig;
    void relationsEvent_hook(FactionRelations* self, Faction* other, FactionRelations::FactionEvent event, float mult)
    {
        if (other == self->me && game::activeOrRecent())
        {
            sparlog::trace(key("affectRelationsEvent", event, 0),
                LogLine("trace").s("fn", "affectRelations_skipped").i("event", event).f("mult", mult));
            return;
        }
        relationsEvent_orig(self, other, event, mult);
    }

    RelationsAmount relationsAmount_orig;
    void relationsAmount_hook(FactionRelations* self, Faction* other, float amount, float mult)
    {
        if (other == self->me && game::activeOrRecent())
        {
            sparlog::trace("affectRelationsAmount",
                LogLine("trace").s("fn", "affectRelations_skipped").f("amount", amount).f("mult", mult));
            return;
        }
        relationsAmount_orig(self, other, amount, mult);
    }

    void (*notifyAttack_orig)(Character*, Character*);
    void notifyAttack_hook(Character* self, Character* attacker)
    {
        if (self && attacker && (game::recentSession(self) || game::recentSession(attacker))
            && self->isPlayerCharacter() && attacker->isPlayerCharacter())
        {
            sparlog::trace(key("notifyAttack", game::idOf(attacker), game::idOf(self)),
                LogLine("trace").s("fn", "notifyAttack_skipped")
                    .i("a", game::idOf(attacker)).i("v", game::idOf(self)));
            return;
        }
        notifyAttack_orig(self, attacker);
    }

    // hitting a co-member must not be recorded as a crime against one's own side
    bool (*setCrime_orig)(BountyManager*, CrimeEnum, Faction*, const hand&);
    bool setCrime_hook(BountyManager* self, CrimeEnum crime, Faction* against, const hand& at)
    {
        Character* c = self->me;
        if ((crime == CRIME_ASSAULT || crime == CRIME_ASSAULT_VIP || crime == CRIME_MURDER)
            && c && game::activeOrRecent() && game::recentSession(c) && against == c->getFaction())
        {
            sparlog::trace(key("setCrime", game::idOf(c), crime),
                LogLine("trace").s("fn", "setCrime_skipped").i("a", game::idOf(c)).i("crime", crime));
            return false;
        }
        return setCrime_orig(self, crime, against, at);
    }

    void (*attackingYou_orig)(Character*, Character*, bool, bool);
    void attackingYou_hook(Character* self, Character* attacker, bool so, bool awareness)
    {
        game::Info victim;
        if (attacker && game::lookup(self, victim))
        {
            bool same = game::sameSpar(attacker, self);
            sparlog::trace(key("attackingYou", game::idOf(attacker), victim.id, so * 2 + same),
                LogLine("trace").s("fn", "attackingYou").i("a", game::idOf(attacker))
                    .s("a_name", attacker->getName()).i("v", victim.id)
                    .b("so", so).b("awareness", awareness).b("same", same));
            if (so)
                game::outsiderAttack(attacker, self, "attacking_you");
        }
        attackingYou_orig(self, attacker, so, awareness);
    }

    // ---- saving and loading ----

    int (*saveGame_orig)(SaveManager*, const std::string&, const std::string&);
    int saveGame_hook(SaveManager* self, const std::string& location, const std::string& name)
    {
        game::beforeSave();
        int result = saveGame_orig(self, location, name);
        game::afterSave();
        return result;
    }

    void (*writeOrders_orig)(AITaskSytem*, GameData*);
    void writeOrders_hook(AITaskSytem* self, GameData* data)
    {
        game::writingOrders(self->me);
        writeOrders_orig(self, data);
    }

    void (*loadPlatoons_orig)(GameWorld*);
    void loadPlatoons_hook(GameWorld* self)
    {
        // before the original: every Character pointer is about to be stale
        game::loadingGame();
        {
            Lock lock(s_boltMutex);
            s_boltOwner.clear();
        }
        loadPlatoons_orig(self);
    }
}

namespace
{
    // the game's "stop" command, which it applies to the selected characters
    void (*stopMovement_orig)(PlayerInterface*);
    void stopMovement_hook(PlayerInterface* self)
    {
        stopMovement_orig(self);
        if (!game::active())
            return;
        std::vector<Character*> selected;
        for (ogre_unordered_set<hand>::type::iterator it = self->selectedCharacters.begin();
             it != self->selectedCharacters.end(); ++it)
            if (Character* c = it->isValid() ? it->getCharacter() : NULL)
                selected.push_back(c);
        game::halted(selected);
    }
}

void installRules()
{
    installHook("Character::update", &Character::_NV_update,
        characterUpdate_hook, &characterUpdate_orig);
    installHook("CombatClassAI::update", &CombatClassAI::_NV_update,
        combatUpdate_hook, &combatUpdate_orig);
    installHook("Character::hitByMeleeAttack", &Character::_NV_hitByMeleeAttack,
        meleeHit_hook, &meleeHit_orig);
    installHook("Character::iShotYou", &Character::iShotYou, shotYou_hook, &shotYou_orig);
    installHook("MedicalSystem::addWound", &MedicalSystem::addWound, wound_hook, &wound_orig);
    installHook("Character::isEnemy", &Character::_NV_isEnemy, isEnemy_hook, &isEnemy_orig);
    installHook("Character::isAlly", &Character::_NV_isAlly, isAlly_hook, &isAlly_orig);
    installHook("Character::iShouldntAggravateThisTarget",
        &Character::iShouldntAggravateThisTarget,
        shouldntAggravate_hook, &shouldntAggravate_orig);
    installHook("CombatClass::isFightingAnAllyOfMine", &CombatClass::isFightingAnAllyOfMine,
        fightingAlly_hook, &fightingAlly_orig);
    installHook("CombatClass::areYouFightingAndInNeedOfHelp",
        &CombatClass::areYouFightingAndInNeedOfHelp, needsHelp_hook, &needsHelp_orig);
    installHook("FactionRelations::affectRelations(event)",
        static_cast<void (FactionRelations::*)(Faction*, FactionRelations::FactionEvent, float)>(
            &FactionRelations::_NV_affectRelations),
        relationsEvent_hook, &relationsEvent_orig);
    installHook("FactionRelations::affectRelations(amount)",
        static_cast<void (FactionRelations::*)(Faction*, float, float)>(
            &FactionRelations::_NV_affectRelations),
        relationsAmount_hook, &relationsAmount_orig);
    installHook("Character::notifyTheCampaignOfAnAttack",
        &Character::notifyTheCampaignOfAnAttack, notifyAttack_hook, &notifyAttack_orig);
    installHook("BountyManager::setCrime", &BountyManager::setCrime,
        setCrime_hook, &setCrime_orig);
    installHook("Character::attackingYou", &Character::attackingYou,
        attackingYou_hook, &attackingYou_orig);
    installHook("Character::underMeleeAttackUpdate",
        &Character::_isLiterallyUnderMeleeAttackRightNowForSure_update,
        meleeFlag_hook, &meleeFlag_orig);
    installHook("PlayerInterface::stopCharactersMovement",
        &PlayerInterface::stopCharactersMovement, stopMovement_hook, &stopMovement_orig);
    installHook("SaveManager::saveGame", &SaveManager::saveGame,
        saveGame_hook, &saveGame_orig);
    installHook("AITaskSytem::serialise", &AITaskSytem::_NV_serialise,
        writeOrders_hook, &writeOrders_orig);
    installHook("GameWorld::loadAllPlatoons", &GameWorld::loadAllPlatoons,
        loadPlatoons_hook, &loadPlatoons_orig);
}
