// Session rules, with no game headers so they can be tested natively.
//
// The game side describes every fighter each frame (View), and the Registry
// answers with commands to carry out (Cmd). Fighters and sessions are small
// positive integers.
#pragma once

#include <cstddef>
#include <map>
#include <vector>

namespace spar
{
    // View::target values that are not fighter ids
    const int NO_TARGET = 0;
    const int OUTSIDER = -1; // someone who is not in any spar

    enum LeaveWhy
    {
        L_KO,
        L_DEAD,
        L_CARRIED,
        L_GONE,      // unloaded or destroyed
        L_IDLE,      // stopped fighting for too long
        L_OFFTARGET, // went for an outsider
        L_SWITCHED,  // moved to another spar
        L_SESSION_END,
        L_MOVED,     // given a move order
        L_HALTED,    // told to halt
        L_HURT,      // a body part down to the health limit
        L_PASSIVE    // set to passive
    };

    enum EndWhy
    {
        E_WINNER,    // one left standing after the others went down
        E_DRAW,      // nobody left standing
        E_ABANDONED, // too few left, not because the others went down
        E_OUTSIDER,  // someone outside the spar attacked a member
        E_DISABLED   // sparring was switched off
    };

    enum EngageWhy
    {
        G_START,
        G_JOIN,
        G_RETARGET, // the previous opponent left
        G_ADOPT,    // the game already switched to another member; no orders needed
        G_NEAREST,  // the game has nobody (or an outsider): fall back, no orders
        G_MELEE     // a shooter who has to fight hand to hand: order it
    };

    enum CmdType
    {
        C_ENGAGE, // id attacks other; why = EngageWhy
        C_LEAVE,  // id is no longer a member; why = LeaveWhy
        C_END,    // session over; why = EndWhy, id = winner or 0
        C_NUDGE   // remind other that id is attacking
    };

    inline const char* leaveName(int why)
    {
        static const char* const names[] = { "ko", "dead", "carried", "gone",
            "idle", "off_target", "switched", "session_end", "moved", "halted", "hurt", "passive" };
        return why >= 0 && why < 12 ? names[why] : "?";
    }

    inline const char* endName(int why)
    {
        static const char* const names[] = { "winner", "draw", "abandoned",
            "outsider", "disabled" };
        return why >= 0 && why < 5 ? names[why] : "?";
    }

    inline const char* engageName(int why)
    {
        static const char* const names[] = { "start", "join", "retarget", "adopt", "nearest",
            "melee_switch" };
        return why >= 0 && why < 6 ? names[why] : "?";
    }

    struct Cmd
    {
        Cmd(CmdType t, int s, int i, int o, int w)
            : type(t), session(s), id(i), other(o), why(w) {}
        CmdType type;
        int session;
        int id;
        int other;
        int why;
    };
    typedef std::vector<Cmd> Cmds;

    // what one fighter looks like this frame
    struct View
    {
        View() : gone(false), dead(false), ko(false), carried(false),
            inCombat(false), ranged(false), mustMelee(false),
            moving(false), moveOrdered(false), dying(false), hurt(false), passive(false), health(1), target(NO_TARGET), x(0), y(0), z(0) {}
        bool gone;
        bool dead;
        bool ko;
        bool carried;
        bool inCombat;
        bool ranged; // in ranged combat
        bool mustMelee; // carries a crossbow, cannot use it, and is not under a move order
        bool moving; // walking or running; only logged
        bool moveOrdered; // doing a move the player ordered
        bool dying;
        bool hurt;     // a body part is down to the health limit
        bool passive;
        float health;  // the worst body part, as a fraction of its maximum
        int target; // fighter id, NO_TARGET or OUTSIDER
        float x, y, z;
    };
    typedef std::map<int, View> Views;

    // times are in milliseconds of unpaused game time
    struct Limits
    {
        Limits() : timeout(3000), nudge(1000) {}
        // not fighting (in combat with a member targeted) this long: dropped
        int timeout;
        int nudge;
    };

    struct Member
    {
        Member() : id(0), opp(0), idle(0), nudge(0), closing(0), fought(false),
            moveOrdered(true) {}
        int id;
        int opp;
        int idle; // how long they have not been fighting
        int nudge;
        int closing; // until a melee order may be repeated
        bool fought; // has been fighting since entering
        // last tick's View::moveOrdered. Starts true: a move already under way
        // on entering is not a new order.
        bool moveOrdered;
    };

    struct Session
    {
        int id;
        std::vector<Member> members;

        int indexOf(int fighter) const
        {
            for (size_t i = 0; i < members.size(); ++i)
                if (members[i].id == fighter)
                    return static_cast<int>(i);
            return -1;
        }
    };

    class Registry
    {
    public:
        Registry() : nextSession_(1) {}

        Limits limits;

        const std::vector<Session>& sessions() const { return sessions_; }

        // 0 if the fighter is not in a spar
        int sessionOf(int fighter) const
        {
            for (size_t i = 0; i < sessions_.size(); ++i)
                if (sessions_[i].indexOf(fighter) >= 0)
                    return sessions_[i].id;
            return 0;
        }

        int opponentOf(int fighter) const
        {
            for (size_t i = 0; i < sessions_.size(); ++i)
            {
                int at = sessions_[i].indexOf(fighter);
                if (at >= 0)
                    return sessions_[i].members[at].opp;
            }
            return 0;
        }

        // whether these are exactly the members of one spar
        bool together(const std::vector<int>& ids) const
        {
            for (size_t i = 0; i < sessions_.size(); ++i)
            {
                if (sessions_[i].members.size() != ids.size())
                    continue;
                size_t found = 0;
                while (found < ids.size() && sessions_[i].indexOf(ids[found]) >= 0)
                    ++found;
                if (found == ids.size())
                    return true;
            }
            return false;
        }

        // A new spar of the given fighters, who leave any spar they are in.
        // Each starts on the nearest of the others, by the positions in `views`. 0 if there are fewer than two different
        // fighters, or they already make up a spar.
        int start(const std::vector<int>& ids, Cmds& out, const Views& views = Views())
        {
            if (ids.size() < 2)
                return 0;
            for (size_t i = 0; i < ids.size(); ++i)
            {
                if (ids[i] <= 0)
                    return 0;
                for (size_t j = 0; j < i; ++j)
                    if (ids[j] == ids[i])
                        return 0;
            }
            if (together(ids))
                return 0;

            for (size_t i = 0; i < ids.size(); ++i)
            {
                Session* old = find(sessionOf(ids[i]));
                if (!old)
                    continue;
                int oldId = old->id;
                removeMember(*old, ids[i], L_SWITCHED, out);
                settle(oldId, false, out);
            }

            Session s;
            s.id = nextSession_++;
            for (size_t i = 0; i < ids.size(); ++i)
                s.members.push_back(fresh(ids[i], 0));
            for (size_t i = 0; i < ids.size(); ++i)
                s.members[i].opp = nearest(s, ids[i], views);
            sessions_.push_back(s);
            for (size_t i = 0; i < s.members.size(); ++i)
                out.push_back(Cmd(C_ENGAGE, s.id, s.members[i].id, s.members[i].opp, G_START));
            return s.id;
        }

        // Adds `fighter` to the spar `target` is in, attacking `target`.
        bool join(int fighter, int target, Cmds& out)
        {
            int to = sessionOf(target);
            if (fighter <= 0 || fighter == target || to == 0 || sessionOf(fighter) == to)
                return false;

            Session* old = find(sessionOf(fighter));
            if (old)
            {
                int oldId = old->id;
                removeMember(*old, fighter, L_SWITCHED, out);
                settle(oldId, false, out);
            }

            Session* s = find(to);
            s->members.push_back(fresh(fighter, target));
            out.push_back(Cmd(C_ENGAGE, to, fighter, target, G_JOIN));
            return true;
        }

        // Ends a spar. Does nothing if there is no such spar.
        void end(int session, EndWhy why, Cmds& out)
        {
            Session* s = find(session);
            if (!s)
                return;
            while (!s->members.empty())
                removeMember(*s, s->members.front().id, L_SESSION_END, out);
            out.push_back(Cmd(C_END, session, 0, 0, why));
            erase(session);
        }

        // Takes these out together, so that none of them is counted as the
        // survivor of a spar the others leave.
        void quit(const std::vector<int>& ids, LeaveWhy why, Cmds& out)
        {
            std::vector<int> left;
            for (size_t i = 0; i < ids.size(); ++i)
            {
                Session* s = find(sessionOf(ids[i]));
                if (!s)
                    continue;
                left.push_back(s->id);
                removeMember(*s, ids[i], why, out);
            }
            for (size_t i = 0; i < left.size(); ++i)
                settle(left[i], false, out);
        }

        // forgets everything without commands (game load)
        void clear() { sessions_.clear(); }

        void tick(int dtMs, const Views& views, Cmds& out)
        {
            std::vector<int> ids;
            for (size_t i = 0; i < sessions_.size(); ++i)
                ids.push_back(sessions_[i].id);
            for (size_t i = 0; i < ids.size(); ++i)
                tickSession(ids[i], dtMs, views, out);
        }

    private:
        std::vector<Session> sessions_;
        int nextSession_;

        Member fresh(int id, int opp) const
        {
            Member m;
            m.id = id;
            m.opp = opp;
            m.nudge = limits.nudge;
            return m;
        }

        Session* find(int id)
        {
            for (size_t i = 0; i < sessions_.size(); ++i)
                if (sessions_[i].id == id)
                    return &sessions_[i];
            return NULL;
        }

        void erase(int id)
        {
            for (size_t i = 0; i < sessions_.size(); ++i)
                if (sessions_[i].id == id)
                {
                    sessions_.erase(sessions_.begin() + i);
                    return;
                }
        }

        static void removeMember(Session& s, int fighter, LeaveWhy why, Cmds& out)
        {
            int at = s.indexOf(fighter);
            if (at < 0)
                return;
            s.members.erase(s.members.begin() + at);
            out.push_back(Cmd(C_LEAVE, s.id, fighter, 0, why));
        }

        // Ends the spar if fewer than two are left. `byDown` says the last
        // departure was a fighter going down, which makes the survivor a winner.
        bool settle(int session, bool byDown, Cmds& out)
        {
            Session* s = find(session);
            if (!s || s->members.size() >= 2)
                return false;
            int survivor = s->members.empty() ? 0 : s->members.front().id;
            EndWhy why = !byDown ? E_ABANDONED : survivor ? E_WINNER : E_DRAW;
            if (survivor)
                removeMember(*s, survivor, L_SESSION_END, out);
            out.push_back(Cmd(C_END, session, why == E_WINNER ? survivor : 0, 0, why));
            erase(session);
            return true;
        }

        static float distanceSquared(const View& a, const View& b)
        {
            float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
            return x * x + y * y + z * z;
        }

        // the nearest other member; the first of them if positions are equal
        static int nearest(const Session& s, int fighter, const Views& views)
        {
            Views::const_iterator mine = views.find(fighter);
            int best = 0;
            float bestDistance = 0;
            for (size_t i = 0; i < s.members.size(); ++i)
            {
                int other = s.members[i].id;
                if (other == fighter)
                    continue;
                Views::const_iterator theirs = views.find(other);
                float distance = mine == views.end() || theirs == views.end()
                    ? 0 : distanceSquared(mine->second, theirs->second);
                if (!best || distance < bestDistance)
                {
                    best = other;
                    bestDistance = distance;
                }
            }
            return best;
        }

        static bool down(const View& v)
        {
            return v.gone || v.dead || v.ko || v.carried || v.hurt || v.passive;
        }

        void tickSession(int session, int dtMs, const Views& views, Cmds& out)
        {
            Session* s = find(session);
            if (!s)
                return;

            // who went down
            std::vector<int> downIds;
            std::vector<LeaveWhy> downWhy;
            for (size_t i = 0; i < s->members.size(); ++i)
            {
                Views::const_iterator v = views.find(s->members[i].id);
                if (v != views.end() && !down(v->second))
                    continue;
                downIds.push_back(s->members[i].id);
                if (v == views.end() || v->second.gone)
                    downWhy.push_back(L_GONE);
                else if (v->second.dead)
                    downWhy.push_back(L_DEAD);
                else if (v->second.ko)
                    downWhy.push_back(L_KO);
                else if (v->second.carried)
                    downWhy.push_back(L_CARRIED);
                else if (v->second.hurt)
                    downWhy.push_back(L_HURT);
                else
                    downWhy.push_back(L_PASSIVE);
            }
            bool anyFell = false;
            for (size_t i = 0; i < downIds.size(); ++i)
            {
                removeMember(*s, downIds[i], downWhy[i], out);
                anyFell = anyFell || (downWhy[i] != L_GONE && downWhy[i] != L_PASSIVE);
            }
            if (settle(session, anyFell, out))
                return;

            // replace opponents who have left
            for (size_t i = 0; i < s->members.size(); ++i)
            {
                Member& m = s->members[i];
                if (s->indexOf(m.opp) >= 0)
                    continue;
                // whoever the game already has them attacking, if a member
                int current = views.find(m.id)->second.target;
                bool adopt = current != m.id && s->indexOf(current) >= 0;
                m.opp = adopt ? current : nearest(*s, m.id, views);
                out.push_back(Cmd(C_ENGAGE, session, m.id, m.opp,
                    adopt ? G_ADOPT : current == OUTSIDER ? G_NEAREST : G_RETARGET));
            }

            // who stopped fighting
            std::vector<int> quitIds;
            std::vector<LeaveWhy> quitWhy;
            for (size_t i = 0; i < s->members.size(); ++i)
            {
                Member& m = s->members[i];
                const View& v = views.find(m.id)->second;

                if (v.target != m.opp && v.target != m.id && s->indexOf(v.target) >= 0)
                {
                    m.opp = v.target;
                    out.push_back(Cmd(C_ENGAGE, session, m.id, m.opp, G_ADOPT));
                }
                else if (v.target == NO_TARGET)
                {
                    int closest = nearest(*s, m.id, views);
                    if (closest != m.opp)
                    {
                        m.opp = closest;
                        out.push_back(Cmd(C_ENGAGE, session, m.id, m.opp, G_NEAREST));
                    }
                }

                bool fighting = v.inCombat && v.target == m.opp;
                m.fought = m.fought || fighting;
                m.idle = fighting ? 0 : m.idle + dtMs;
                bool newMove = v.moveOrdered && !m.moveOrdered;
                m.moveOrdered = v.moveOrdered;

                // The game does not start a melee against a squadmate for a
                // shooter.
                m.closing = m.closing > 0 ? m.closing - dtMs : 0;
                if (v.mustMelee && !v.inCombat && v.target != OUTSIDER && !m.closing)
                {
                    m.closing = limits.nudge;
                    out.push_back(Cmd(C_ENGAGE, session, m.id, m.opp, G_MELEE));
                }

                // A clear break counts at once. Before they have first fought,
                // an outsider may be a target left over from before.
                if (newMove)
                    quitWhy.push_back(L_MOVED);
                else if (v.target == OUTSIDER && m.fought)
                    quitWhy.push_back(L_OFFTARGET);
                else if (m.idle > 0 && m.idle >= limits.timeout) // 0 is "at once"
                    quitWhy.push_back(v.target == OUTSIDER ? L_OFFTARGET : L_IDLE);
                else
                    continue;
                quitIds.push_back(m.id);
            }
            for (size_t i = 0; i < quitIds.size(); ++i)
                removeMember(*s, quitIds[i], quitWhy[i], out);
            if (settle(session, false, out))
                return;

            for (size_t i = 0; i < s->members.size(); ++i)
            {
                Member& m = s->members[i];
                m.nudge -= dtMs;
                if (m.nudge > 0 || s->indexOf(m.opp) < 0)
                    continue;
                m.nudge = limits.nudge;
                out.push_back(Cmd(C_NUDGE, session, m.id, m.opp, 0));
            }
        }
    };
}
