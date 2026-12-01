// What the player can change, kept in settings.ini beside the DLL.
//
// Changed only on the main thread. Hooks on other threads read single values.
#pragma once

const int MAX_TIME_MS = 10000;

struct Settings
{
    bool enabled;
    bool menuButton;   // "Spar" and "Join spar" under the right-click menu
    bool groupButton;  // "Spar" above the squad tabs
    bool portraitMark; // the "S" on a sparrer's portrait
    int damagePercent; // damage between sparring members, 0..100
    // top left corner of the group button, in thousandths of the screen's width
    // and height, 0..1000
    int groupLeft;
    int groupTop;
    // allowed time not fighting, in milliseconds of game time, 0..MAX_TIME_MS;
    // see spar::Limits
    int timeoutMs;
    // a fighter drops out when their worst body part is down to this share of
    // its maximum health, 0..99 percent; 0 is off
    int healthPercent;
    bool speech; // sparrers' spoken lines
    bool debugLog; // log sparring activity to RE_Kenshi_log.txt
};

extern Settings g_settings;

inline float damageMultiplier()
{
    return g_settings.damagePercent / 100.0f;
}

void loadSettings();
void saveSettings();
