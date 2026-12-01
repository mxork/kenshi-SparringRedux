// Connects the session rules (Spar.h) to the game.
//
// Spars change only on the main thread. Hooks, which may run on other threads,
// use the queries here.
#pragma once

#include <string>
#include <vector>

class Character;

namespace game
{
    struct Info
    {
        Info() : id(0), session(0), opponentId(0), opponent(0), ranged(false),
            turret(false) {}
        int id;
        int session;
        int opponentId;
        Character* opponent;
        bool ranged; // set up to shoot
        bool turret; // was manning a turret on entering: left to it
    };

    // false if no spar is running, so hooks can leave early
    bool active();
    // also true for a short while after the last spar ends
    bool activeOrRecent();

    // false unless `c` is in a spar
    bool lookup(const Character* c, Info& out);
    // the spar `c` is in or has just left, or 0
    int recentSession(const Character* c);
    bool sameSpar(const Character* a, const Character* b);
    // the other members of the spar `c` is in
    void sparMates(const Character* c, std::vector<Character*>& out);
    // the id for log lines: 0 for NULL or a character that never sparred
    int idOf(const Character* c);

    // `other` has just stopped being in the spar `c` is in
    bool leftSpar(const Character* c, const Character* other);

    // a member has landed or taken a hit from another (any thread)
    void contact(const Character* c);

    // `attacker` is not part of `victim`'s spar; ends it on the next frame
    void outsiderAttack(Character* attacker, Character* victim, const char* via);

    // true if `c` can take part
    bool eligible(Character* c);

    enum Action { NOTHING, START, JOIN };
    // whether to show the group button: two who could ever spar, not already
    // making up one spar
    bool offerStart(const std::vector<Character*>& fighters);
    // whether the eligible ones among these can start a spar together
    bool canStart(const std::vector<Character*>& fighters);
    // starts it; main thread
    void start(const std::vector<Character*>& fighters);

    // what the menu button should do for this pair
    Action action(Character* selected, Character* target);
    // main thread
    void press(Character* selected, Character* target);

    // the player has told these to halt
    void halted(const std::vector<Character*>& fighters);

    void frame(float time); // main loop
    // ends every spar, restoring the fighters, and forgets them; main thread
    void disable();
    // around the game writing a save: orders to attack another player character
    // are kept out of it, then put back
    void beforeSave();
    void afterSave();
    void writingOrders(Character* c);
    void loadingGame();     // forget everything without touching characters
}
