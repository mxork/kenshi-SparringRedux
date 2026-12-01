// Installs one hook and logs whether it took.
#pragma once

#include "Log.h"

#include <Debug.h>
#include <core/Functions.h>

template <typename Target, typename Detour>
void installHook(const char* name, Target target, Detour detour, Detour* original)
{
    bool ok = KenshiLib::SUCCESS == KenshiLib::AddHook(
        KenshiLib::GetRealAddress(target), detour, original);
    LogLine line = LogLine("hook").s("name", name).b("ok", ok);
    if (ok)
        sparlog::event(line);
    else
    {
        sparlog::always(line);
        ErrorLog(std::string("SparringRedux: could not hook ") + name);
    }
}

void installRules();  // Hooks.cpp: behaviour
void installTrace();  // Trace.cpp: ranged targeting and things to learn from
void installUi();     // Ui.cpp: the button and the main loop
void installOptionsUi(); // OptionsUi.cpp: the settings window
void installMark();      // Mark.cpp: the "S" on a sparrer's portrait
void updateMarks();      // called from the main loop
