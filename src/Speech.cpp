#include "Speech.h"
#include "Log.h"
#include "Settings.h"

#include <kenshi/Character.h>
#include <kenshi/GameData.h>
#include <kenshi/GameWorld.h>
#include <kenshi/Globals.h>

#include <string>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

namespace
{
    // Lines from the game's own dialogue that suit a friendly bout. Each stands
    // alone: none names anyone or needs a reply. They are read from the loaded
    // game data (dialogue line ID and text field), so they are in whatever
    // language the game has them in. English is given in the comments.
    struct Ref
    {
        const char* line;
        const char* field;
    };
    const Ref START[] = {
        { "14738-Dialogue.mod", "text5" }, // Come at me!
        { "48150-Dialogue.mod", "text0" }, // Show me what you've got.
        { "15472-Dialogue.mod", "text6" }, // Show me your skills!
        { "52302-Dialogue.mod", "text6" }, // Let's see what you've got.
        { "15969-Dialogue.mod", "text9" }, // Let's do this.
        { "14726-Dialogue.mod", "text5" }, // Hit me with everything you've got!
        { "4471-dialogue-02.mod", "text2" } }; // Bring it on.
    const Ref YIELD[] = {
        { "52178-Dialogue.mod", "text0" }, // Guess you got me.
        { "43525-Dialogue.mod", "text4" }, // You got me...
        { "15970-Dialogue.mod", "text7" }, // Fine! You win!
        { "8280-Dialogue.mod", "text1" } }; // Not bad! That actually hurt
    const Ref WIN[] = {
        { "17563-Dialogue.mod", "text7" }, // You fought well
        { "17563-Dialogue.mod", "text9" }, // You put up a good battle
        { "17563-Dialogue.mod", "text10" }, // It was a good effort
        { "16162-Dialogue.mod", "text4" }, // Good fightin'
        { "15987-Dialogue.mod", "text6" }, // Hah! Over already?
        { "16152-Dialogue.mod", "text3" } }; // And that's how you fight

    struct Lines
    {
        const Ref* ref;
        int count;
        int percent; // chance of saying one
        const char* name;
    };
    const Lines LINES[] = {
        { START, sizeof(START) / sizeof(START[0]), 25, "start" },
        { YIELD, sizeof(YIELD) / sizeof(YIELD[0]), 35, "yield" },
        { WIN, sizeof(WIN) / sizeof(WIN[0]), 35, "win" } };

    template <class Map>
    std::string valueOf(const Map& map, const std::string& key)
    {
        typename Map::const_iterator found = map.find(key);
        return found == map.end() ? std::string() : found->second;
    }

    // empty if another mod has removed the line
    std::string textOf(const Ref& ref)
    {
        GameData* data = ou ? ou->gamedata.getData(std::string(ref.line)) : NULL;
        return data ? valueOf(data->sdata, ref.field) : std::string();
    }
}

int sparRandom(int n)
{
    // our own, so as not to disturb the game's sequence
    static unsigned long state = GetTickCount();
    state = state * 1664525UL + 1013904223UL;
    return n > 0 ? static_cast<int>((state >> 16) % n) : 0;
}

void speak(Character* c, int session, int id, Occasion occasion)
{
    const Lines& lines = LINES[occasion];
    if (!g_settings.speech || c->isAnimal() || sparRandom(100) >= lines.percent)
        return;
    const Ref& ref = lines.ref[sparRandom(lines.count)];
    std::string line = textOf(ref);
    if (line.empty())
    {
        sparlog::event(LogLine("say_missing").i("s", session).i("id", id)
            .s("occasion", lines.name).s("from", ref.line));
        return;
    }
    sparlog::event(LogLine("say").i("s", session).i("id", id)
        .s("occasion", lines.name).s("from", ref.line).s("line", line));
    c->sayALine(line, false);
}
