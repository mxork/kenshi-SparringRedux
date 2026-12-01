#include "Settings.h"

#include <Debug.h>

#include <cstdlib>
#include <fstream>
#include <string>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

// The group button's default is beside SquadAutonomy's (0.69, 0.788), level with
// the top of the squad panel.
// Half damage, as in the original, which also drops a fighter after about 0.5 s
Settings g_settings = { true, true, true, true, 50, 662, 788, 3000, 0, true, false };

namespace
{
    int clampPlace(int value)
    {
        return value < 0 ? 0 : (value > 1000 ? 1000 : value);
    }

    int clampTime(int value)
    {
        return value < 0 ? 0 : (value > MAX_TIME_MS ? MAX_TIME_MS : value);
    }

    // settings.ini lives next to this DLL, i.e. in the mod folder
    std::string settingsPath()
    {
        HMODULE module = NULL;
        char path[MAX_PATH] = { 0 };
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                    | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCSTR>(&g_settings), &module)
            || !GetModuleFileNameA(module, path, MAX_PATH))
            return "";
        std::string result(path);
        size_t slash = result.find_last_of("\\/");
        if (slash == std::string::npos)
            return "";
        return result.substr(0, slash + 1) + "settings.ini";
    }
}

void loadSettings()
{
    std::ifstream file(settingsPath().c_str());
    std::string line;
    while (std::getline(file, line)) // a missing file keeps the defaults
    {
        size_t equals = line.find('=');
        if (equals == std::string::npos)
            continue;
        std::string key = line.substr(0, equals);
        int value = std::atoi(line.c_str() + equals + 1);
        if (key == "enabled")
            g_settings.enabled = value != 0;
        else if (key == "menuButton")
            g_settings.menuButton = value != 0;
        else if (key == "groupButton")
            g_settings.groupButton = value != 0;
        else if (key == "portraitMark")
            g_settings.portraitMark = value != 0;
        else if (key == "damagePercent")
            g_settings.damagePercent = value < 0 ? 0 : (value > 100 ? 100 : value);
        else if (key == "groupLeft")
            g_settings.groupLeft = clampPlace(value);
        else if (key == "groupTop")
            g_settings.groupTop = clampPlace(value);
        else if (key == "timeoutMs")
            g_settings.timeoutMs = clampTime(value);
        else if (key == "debugLog")
            g_settings.debugLog = value != 0;
        else if (key == "speech")
            g_settings.speech = value != 0;
        else if (key == "healthPercent")
            g_settings.healthPercent = value < 0 ? 0 : (value > 99 ? 99 : value);
    }
}

void saveSettings()
{
    std::ofstream file(settingsPath().c_str());
    file << "enabled=" << (g_settings.enabled ? 1 : 0) << "\n"
         << "menuButton=" << (g_settings.menuButton ? 1 : 0) << "\n"
         << "groupButton=" << (g_settings.groupButton ? 1 : 0) << "\n"
         << "portraitMark=" << (g_settings.portraitMark ? 1 : 0) << "\n"
         << "damagePercent=" << g_settings.damagePercent << "\n"
         << "groupLeft=" << g_settings.groupLeft << "\n"
         << "groupTop=" << g_settings.groupTop << "\n"
         << "timeoutMs=" << g_settings.timeoutMs << "\n"
         << "healthPercent=" << g_settings.healthPercent << "\n"
         << "speech=" << g_settings.speech << "\n"
         << "debugLog=" << g_settings.debugLog << "\n";
    if (!file)
        ErrorLog("SparringRedux: could not save settings.ini");
}
