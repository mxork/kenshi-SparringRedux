// A button on the last tab (MODS) of Kenshi's options screen opens our settings
// window, the same arrangement RE_Kenshi uses for its own.
#include "Config.h"
#include "Game.h"
#include "Hook.h"
#include "Settings.h"

#include <kenshi/gui/OptionsWindow.h>

#include <mygui/MyGUI_Button.h>
#include <mygui/MyGUI_Delegate.h>
#include <mygui/MyGUI_Gui.h>
#include <mygui/MyGUI_LayerManager.h>
#include <mygui/MyGUI_RenderManager.h>
#include <mygui/MyGUI_ScrollBar.h>
#include <mygui/MyGUI_TabControl.h>
#include <mygui/MyGUI_TabItem.h>
#include <mygui/MyGUI_TextBox.h>
#include <mygui/MyGUI_Window.h>

#include <cstdio>
#include <string>

namespace
{
    const char* const OPEN_BUTTON = "SparringReduxOpen";

    MyGUI::Window* s_window = NULL;
    MyGUI::TextBox* s_damageLabel = NULL;

    void showDamage()
    {
        char text[64];
        std::sprintf(text, "Sparring damage multiplier: %.2f", damageMultiplier());
        s_damageLabel->setCaption(text);
    }

    void onChanged()
    {
        saveSettings();
        sparlog::event(LogLine("settings").b("enabled", g_settings.enabled)
            .b("menu_button", g_settings.menuButton)
            .b("group_button", g_settings.groupButton)
            .b("portrait_mark", g_settings.portraitMark)
            .i("group_left", g_settings.groupLeft).i("group_top", g_settings.groupTop)
            .f("damage_mult", damageMultiplier()).i("limit_timeout", g_settings.timeoutMs)
            .i("health_limit", g_settings.healthPercent)
            .b("speech", g_settings.speech).b("debug", g_settings.debugLog));
    }

    // one handler per tick box
    template <bool Settings::*Field>
    void onTick(MyGUI::Widget* sender)
    {
        MyGUI::Button* box = sender->castType<MyGUI::Button>();
        g_settings.*Field = !(g_settings.*Field);
        box->setStateSelected(g_settings.*Field);
        onChanged();
        if (!g_settings.enabled)
            game::disable(); // does nothing if no spar has happened
    }

    void onDamage(MyGUI::ScrollBar*, size_t position)
    {
        g_settings.damagePercent = static_cast<int>(position);
        showDamage();
        onChanged();
    }

    // the time slider, 100 ms per position
    const int TIME_STEP = 100;
    MyGUI::TextBox* s_timeLabel = NULL;

    void showTime()
    {
        char text[64];
        std::sprintf(text, "Allowed time not fighting: %.1f s", g_settings.timeoutMs / 1000.0f);
        s_timeLabel->setCaption(text);
    }

    void onTime(MyGUI::ScrollBar*, size_t position)
    {
        g_settings.timeoutMs = static_cast<int>(position) * TIME_STEP;
        showTime();
        onChanged();
    }

    MyGUI::TextBox* s_healthLabel = NULL;

    void showHealth()
    {
        char text[64];
        if (g_settings.healthPercent)
            std::sprintf(text, "Stop when a body part is down to: %d%%", g_settings.healthPercent);
        else
            std::sprintf(text, "Stop at health limit: off");
        s_healthLabel->setCaption(text);
    }

    void onHealth(MyGUI::ScrollBar*, size_t position)
    {
        g_settings.healthPercent = static_cast<int>(position);
        showHealth();
        onChanged();
    }

    // the group button's place, one slider position per thousandth of the screen
    MyGUI::TextBox* s_leftLabel = NULL;
    MyGUI::TextBox* s_topLabel = NULL;

    void showPlace()
    {
        char text[64];
        std::sprintf(text, "Group spar button, from left: %.1f%%", g_settings.groupLeft / 10.0f);
        s_leftLabel->setCaption(text);
        std::sprintf(text, "Group spar button, from top: %.1f%%", g_settings.groupTop / 10.0f);
        s_topLabel->setCaption(text);
    }

    template <int Settings::*Field>
    void onPlace(MyGUI::ScrollBar*, size_t position)
    {
        g_settings.*Field = static_cast<int>(position);
        showPlace();
        onChanged();
    }

    // smaller than the skin's own text, in step with the screen
    void shrinkText(MyGUI::TextBox* label)
    {
        label->setFontHeight(
            MyGUI::RenderManager::getInstance().getViewSize().height * 17 / 1000);
    }

    // a caption with a slider under it; returns the caption
    MyGUI::TextBox* addSlider(MyGUI::Widget* parent, float y, size_t range, size_t position,
        void (*handler)(MyGUI::ScrollBar*, size_t), const char* name)
    {
        MyGUI::TextBox* label = parent->createWidgetReal<MyGUI::TextBox>("Kenshi_GenericTextBoxFlat",
            0.04f, y, 0.92f, 0.050f, MyGUI::Align::Default, std::string(name) + "Label");
        shrinkText(label);
        MyGUI::ScrollBar* bar = parent->createWidgetReal<MyGUI::ScrollBar>("Kenshi_ScrollBar",
            0.04f, y + 0.054f, 0.92f, 0.034f, MyGUI::Align::Default, name);
        bar->setScrollRange(range); // positions 0..range - 1
        bar->setScrollPosition(position);
        bar->eventScrollChangePosition += MyGUI::newDelegate(handler);
        return label;
    }

    void onWindowButton(MyGUI::Window* sender, const std::string& name)
    {
        if (name == "close")
            sender->setVisible(false);
    }

    void addTick(MyGUI::Widget* parent, float y, const char* caption, bool value,
        void (*handler)(MyGUI::Widget*), const char* name)
    {
        MyGUI::TextBox* label = parent->createWidgetReal<MyGUI::TextBox>("Kenshi_GenericTextBoxFlat",
            0.04f, y, 0.84f, 0.050f, MyGUI::Align::Default, std::string(name) + "Label");
        label->setCaption(caption);
        shrinkText(label);
        MyGUI::Button* box = parent->createWidgetReal<MyGUI::Button>("Kenshi_TickBoxSkin",
            0.905f, y + 0.003f, 0.055f, 0.045f, MyGUI::Align::Default, name);
        box->setStateSelected(value);
        box->eventMouseButtonClick += MyGUI::newDelegate(handler);
    }

    void createSettingsWindow()
    {
        s_window = MyGUI::Gui::getInstance().createWidgetReal<MyGUI::Window>("Kenshi_WindowCX",
            0.36f, 0.19f, 0.28f, 0.62f, MyGUI::Align::Center, "Window", "SparringReduxWindow");
        s_window->setCaption("Sparring Redux");
        s_window->eventWindowButtonPressed += MyGUI::newDelegate(onWindowButton);
        MyGUI::Widget* client = s_window->getClientWidget();

        addTick(client, 0.016f, "Enable sparring", g_settings.enabled,
            onTick<&Settings::enabled>, "SparringReduxEnabled");
        addTick(client, 0.077f, "Show spar button in right-click menu", g_settings.menuButton,
            onTick<&Settings::menuButton>, "SparringReduxMenuButton");
        addTick(client, 0.138f, "Show spar button when group selected", g_settings.groupButton,
            onTick<&Settings::groupButton>, "SparringReduxGroupTick");
        addTick(client, 0.199f, "Show portrait sparring indicator", g_settings.portraitMark,
            onTick<&Settings::portraitMark>, "SparringReduxMarkTick");
        addTick(client, 0.260f, "Sparring dialog", g_settings.speech,
            onTick<&Settings::speech>, "SparringReduxSpeechTick");
        addTick(client, 0.321f, "Debug logging", g_settings.debugLog,
            onTick<&Settings::debugLog>, "SparringReduxDebugTick");

        s_damageLabel = addSlider(client, 0.385f, 101, g_settings.damagePercent,
            onDamage, "SparringReduxDamage");
        showDamage();
        s_healthLabel = addSlider(client, 0.507f, 100, g_settings.healthPercent,
            onHealth, "SparringReduxHealth");
        showHealth();
        s_timeLabel = addSlider(client, 0.629f, MAX_TIME_MS / TIME_STEP + 1,
            g_settings.timeoutMs / TIME_STEP, onTime, "SparringReduxTime");
        showTime();
        s_leftLabel = addSlider(client, 0.751f, 1001, g_settings.groupLeft,
            onPlace<&Settings::groupLeft>, "SparringReduxGroupLeft");
        s_topLabel = addSlider(client, 0.873f, 1001, g_settings.groupTop,
            onPlace<&Settings::groupTop>, "SparringReduxGroupTop");
        showPlace();
    }

    void onOpen(MyGUI::Widget*)
    {
        if (!s_window)
            createSettingsWindow();
        s_window->setVisible(true);
        // showing it again does not raise it above the options window
        MyGUI::LayerManager::getInstance().upLayerItem(s_window);
    }

    // Other mods put buttons on this tab too (RE_Kenshi's is at the top), in no
    // particular order, so take the highest place in the same column that no
    // other button covers.
    void placeOpenButton(MyGUI::Widget* button)
    {
        MyGUI::Widget* tab = button->getParent();
        if (!tab)
            return;
        MyGUI::IntCoord at = button->getCoord();
        const int pitch = tab->getHeight() * 6 / 100;
        for (int slot = 0; slot < 15; ++slot)
        {
            at.top = tab->getHeight() * 2 / 100 + slot * pitch;
            bool free = true;
            for (size_t i = 0; free && i < tab->getChildCount(); ++i)
            {
                MyGUI::Widget* other = tab->getChildAt(i);
                if (other == button || !other->getVisible()
                    || !other->castType<MyGUI::Button>(false))
                    continue;
                MyGUI::IntCoord o = other->getCoord();
                free = at.left + at.width <= o.left || o.left + o.width <= at.left
                    || at.top + at.height <= o.top || o.top + o.height <= at.top;
            }
            if (free)
            {
                button->setPosition(at.left, at.top);
                sparlog::event(LogLine("options_button").i("slot", slot)
                    .i("x", at.left).i("y", at.top));
                return;
            }
        }
    }

    // Mods whose hooks run after ours add their buttons later, so look again on
    // the next frame.
    bool s_placeAgain = false;

    void onFrame(float)
    {
        if (!s_placeAgain)
            return;
        s_placeAgain = false;
        if (MyGUI::Widget* button = MyGUI::Gui::getInstance().findWidgetT(OPEN_BUTTON, false))
            placeOpenButton(button);
    }

    void (*create_orig)(OptionsWindow*);
    void create_hook(OptionsWindow* self)
    {
        create_orig(self);

        MyGUI::TabControl* tabs = self->tabs;
        if (!tabs || tabs->getItemCount() == 0)
            return;
        MyGUI::TabItem* modsTab = tabs->getItemAt(tabs->getItemCount() - 1);
        if (modsTab->findWidget(OPEN_BUTTON))
            return;
        // the height is chosen by placeOpenButton
        MyGUI::Button* button = modsTab->createWidgetReal<MyGUI::Button>("Kenshi_Button1",
            0.7f, 0.14f, 0.25f, 0.05f, MyGUI::Align::Top | MyGUI::Align::Left, OPEN_BUTTON);
        button->setCaption("Sparring settings");
        button->eventMouseButtonClick += MyGUI::newDelegate(onOpen);
        placeOpenButton(button);

        static bool listening = false;
        if (!listening)
        {
            MyGUI::Gui::getInstance().eventFrameStart += MyGUI::newDelegate(onFrame);
            listening = true;
        }
        s_placeAgain = true;
    }
}

void installOptionsUi()
{
    installHook("OptionsWindow::create", &OptionsWindow::create, create_hook, &create_orig);
}
