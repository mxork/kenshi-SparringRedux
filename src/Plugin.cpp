#include "Config.h"
#include "Hook.h"
#include "Log.h"
#include "Settings.h"

#include <Debug.h>

__declspec(dllexport) void startPlugin()
{
    sparlog::init();
    loadSettings();
    sparlog::always(LogLine("load").s("version", SPAR_VERSION).i("trace", SPAR_TRACE)
        .b("debug", g_settings.debugLog)
        .b("enabled", g_settings.enabled).b("menu_button", g_settings.menuButton)
        .b("group_button", g_settings.groupButton)
            .b("portrait_mark", g_settings.portraitMark)
            .i("group_left", g_settings.groupLeft).i("group_top", g_settings.groupTop)
        .f("damage_mult", damageMultiplier()).i("limit_timeout", g_settings.timeoutMs)
            .i("health_limit", g_settings.healthPercent)
            .b("speech", g_settings.speech));
    installRules();
    installTrace();
    installUi();
    installOptionsUi();
    installMark();
    sparlog::always(LogLine("loaded"));
    sparlog::flush();
}
