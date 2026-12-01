// The button under the right-click menu and the one above the squad tabs, kept up to date from the main loop.
#include "Config.h"
#include "Game.h"
#include "Hook.h"
#include "Settings.h"

#include <kenshi/Character.h>
#include <kenshi/GameWorld.h>
#include <kenshi/Globals.h>
#include <kenshi/gui/ForgottenGUI.h>
#include <kenshi/gui/MainBarGUI.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/util/hand.h>
#include <kenshi/util/lektor.h>
#include <mygui/common/baselayout/BaseLayout.h>
// PlayerInterface.h and gui/ContextMenu.h both define ContextMenu; keep the
// first, and from the second take only ContextMenuGUI
#define ContextMenu ContextMenu_unused
#include <kenshi/gui/ContextMenu.h>
#undef ContextMenu
#include <kenshi/util/hand.h>

#include <mygui/MyGUI_Button.h>
#include <mygui/MyGUI_Delegate.h>
#include <mygui/MyGUI_Gui.h>
#include <mygui/MyGUI_InputManager.h>
#include <mygui/MyGUI_LayerManager.h>
#include <mygui/MyGUI_RenderManager.h>
#include <mygui/MyGUI_TabControl.h>

#include <windows.h>

#include <cstdio>
#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    const int WIDTH = 130;
    const int HEIGHT = 30;

    MyGUI::Button* s_button = NULL;
    bool s_chinese = false;
    // what the button on screen would act on
    hand s_selected;
    hand s_target;

    bool chineseGame()
    {
        std::ifstream settings("settings.cfg");
        std::string line;
        while (std::getline(settings, line))
            if ((line.find("language=") == 0 || line.find("steam_language=") == 0)
                && (line.find("zh") != std::string::npos
                    || line.find("chinese") != std::string::npos))
                return true;
        return false;
    }

    void press()
    {
        Character* selected = s_selected.isValid() ? s_selected.getCharacter() : NULL;
        Character* target = s_target.isValid() ? s_target.getCharacter() : NULL;
        if (!selected || !target)
            return;
        game::press(selected, target);
        s_button->setVisible(false);
        if (ou && ou->player)
            ou->player->contextMenu.showContextMenu(false, NULL);
    }

    void onClick(MyGUI::Widget*)
    {
        press();
    }

    void onPressed(MyGUI::Widget*, int, int, MyGUI::MouseButton button)
    {
        // the menu is opened with the right button, which may still be in use
        if (button == MyGUI::MouseButton::Right)
            press();
    }

    // the open context menu on a character, if any
    ContextMenuGUI* openMenu()
    {
        ContextMenu& menu = ou->player->contextMenu;
        ContextMenuGUI* both[2] = { menu.menuGUI, menu.menuGUI2 };
        for (int i = 0; i < 2; ++i)
            if (both[i] && both[i]->getVisible() && both[i]->getMainWidget()
                && both[i]->contextMenuTarget.isValid()
                && both[i]->contextMenuTarget.getCharacter())
                return both[i];
        return NULL;
    }

    // The game's menu picks an entry when the right button is let go over it.
    // That press began outside our button, so MyGUI sends it no event.
    void checkRightRelease()
    {
        static bool wasDown = false;
        int key = GetSystemMetrics(SM_SWAPBUTTON) ? VK_LBUTTON : VK_RBUTTON;
        bool down = (GetAsyncKeyState(key) & 0x8000) != 0;
        bool released = wasDown && !down;
        wasDown = down;
        if (!released || !s_button || !s_button->getVisible())
            return;
        MyGUI::InputManager* input = MyGUI::InputManager::getInstancePtr();
        if (!input)
            return;
        const MyGUI::IntPoint& mouse = input->getMousePosition();
        MyGUI::IntCoord at = s_button->getAbsoluteCoord();
        bool over = mouse.left >= at.left && mouse.left < at.left + at.width
            && mouse.top >= at.top && mouse.top < at.top + at.height;
        sparlog::event(LogLine("trace").s("fn", "right_release").b("over", over)
            .i("x", mouse.left).i("y", mouse.top)
            .i("button_x", at.left).i("button_y", at.top));
        if (over)
            press();
    }

    void createButton()
    {
        MyGUI::Gui* gui = MyGUI::Gui::getInstancePtr();
        if (!gui)
            return;
        s_chinese = chineseGame();
        s_button = gui->createWidget<MyGUI::Button>("Kenshi_Button1", 0, 0, WIDTH, HEIGHT,
            MyGUI::Align::Default, "Window", "SparringReduxButton");
        s_button->setVisible(false);
        s_button->eventMouseButtonClick += MyGUI::newDelegate(onClick);
        s_button->eventMouseButtonPressed += MyGUI::newDelegate(onPressed);
        sparlog::event(LogLine("button_created").b("chinese", s_chinese));
    }

    // the lowest of the menu's own entry buttons
    void lowestEntry(MyGUI::Widget* widget, MyGUI::IntCoord& found, bool& any)
    {
        for (size_t i = 0; i < widget->getChildCount(); ++i)
        {
            MyGUI::Widget* child = widget->getChildAt(i);
            if (!child->getVisible())
                continue;
            if (child->castType<MyGUI::Button>(false))
            {
                MyGUI::IntCoord at = child->getAbsoluteCoord();
                if (!any || at.top > found.top)
                    found = at;
                any = true;
            }
            else
                lowestEntry(child, found, any);
        }
    }

    // under the menu, in the column of its entries; above it if there is no room
    void placeButton(ContextMenuGUI* menu)
    {
        MyGUI::IntCoord panel = menu->getMainWidget()->getAbsoluteCoord();
        MyGUI::IntCoord entry(panel.left, panel.top, panel.width, HEIGHT);
        bool any = false;
        if (menu->optionsList)
            lowestEntry(menu->optionsList, entry, any);

        const MyGUI::IntSize& screen = MyGUI::RenderManager::getInstance().getViewSize();
        int y = panel.top + panel.height;
        if (y + entry.height > screen.height)
            y = panel.top - entry.height;
        s_button->setCoord(entry.left, y, entry.width, entry.height);

        char key[64];
        sprintf(key, "place/%d/%d/%d", entry.left, y, entry.width);
        sparlog::trace(key, LogLine("trace").s("fn", "menu_place").b("entries", any)
            .i("x", entry.left).i("y", y).i("width", entry.width).i("height", entry.height)
            .i("panel_x", panel.left).i("panel_y", panel.top)
            .i("panel_width", panel.width).i("panel_height", panel.height)
            .i("entry_y", entry.top));
    }

    void updateButton()
    {
        if (!ou || !ou->player)
        {
            if (s_button)
                s_button->setVisible(false);
            return;
        }
        ContextMenuGUI* menu = openMenu();
        if (!menu)
        {
            if (s_button)
                s_button->setVisible(false);
            return;
        }

        Character* target = menu->contextMenuTarget.getCharacter();
        Character* selected = ou->player->selectedCharacter.isValid()
            ? ou->player->selectedCharacter.getCharacter() : NULL;
        game::Action action = g_settings.menuButton && selected && target
            ? game::action(selected, target) : game::NOTHING;
        sparlog::trace(std::string("menu/") + (selected ? selected->getName() : "-") + "/"
                + (target ? target->getName() : "-"),
            LogLine("trace").s("fn", "context_menu")
                .s("selected", selected ? selected->getName() : "")
                .s("target", target ? target->getName() : "")
                .b("first_gui", menu == ou->player->contextMenu.menuGUI)
                .i("action", action));
        if (action == game::NOTHING)
        {
            if (s_button)
                s_button->setVisible(false);
            return;
        }

        if (!s_button)
            createButton();
        if (!s_button)
            return;
        s_selected = hand(selected);
        s_target = hand(target);
        if (action == game::JOIN)
            s_button->setCaption(MyGUI::UString(s_chinese ? "\xE5\x8A\xA0\xE5\x85\xA5\xE5\x88\x87\xE7\xA3\x8B" : "Join spar"));
        else
            s_button->setCaption(MyGUI::UString(s_chinese ? "\xE5\x88\x87\xE7\xA3\x8B" : "Spar"));

        placeButton(menu);
        if (!s_button->getVisible())
        {
            s_button->setVisible(true);
            MyGUI::LayerManager::getInstance().upLayerItem(s_button);
        }
    }

    const char* const GROUP_BUTTON = "SparringReduxGroupButton";

    std::vector<Character*> selection()
    {
        std::vector<Character*> out;
        ogre_unordered_set<hand>::type& selected = ou->player->selectedCharacters;
        for (ogre_unordered_set<hand>::type::iterator it = selected.begin();
             it != selected.end(); ++it)
        {
            Character* c = it->isValid() ? it->getCharacter() : NULL;
            if (c)
                out.push_back(c);
        }
        return out;
    }

    void onGroupClick(MyGUI::Widget* sender)
    {
        if (!ou || !ou->player)
            return;
        game::start(selection());
        sender->setVisible(false);
    }

    // Placed where the settings say, shown while a group spar can be started. It
    // is found by name each time: the game may rebuild its main bar. Its parent
    // covers the whole screen.
    void updateGroupButton()
    {
        if (!ou || !ou->player || !gui || !gui->mainbar)
            return;
        MyGUI::Widget* squads = gui->mainbar->portraitsTabPanel;
        MyGUI::Widget* parent = squads ? squads->getParent() : NULL;
        if (!parent)
            return;
        MyGUI::Widget* button = parent->findWidget(GROUP_BUTTON);
        bool show = g_settings.groupButton && squads->getVisible()
            && game::offerStart(selection());
        if (!show)
        {
            if (button)
                button->setVisible(false);
            return;
        }
        // 53 by 38 at 1920 x 1080, as tall as SquadAutonomy's button (3.58% of
        // the screen), and kept on the screen
        const MyGUI::IntSize screen = parent->getSize();
        int width = screen.width * 28 / 1000;
        int height = screen.height * 358 / 10000;
        int x = std::min(screen.width * g_settings.groupLeft / 1000, screen.width - width);
        int y = std::min(screen.height * g_settings.groupTop / 1000, screen.height - height);
        if (!button)
        {
            MyGUI::Button* created = parent->createWidget<MyGUI::Button>("Kenshi_Button1",
                x, y, width, height, MyGUI::Align::Default, GROUP_BUTTON);
            created->setCaption(MyGUI::UString(chineseGame()
                ? "\xE5\x88\x87\xE7\xA3\x8B" : "Spar"));
            created->eventMouseButtonClick += MyGUI::newDelegate(onGroupClick);
            sparlog::event(LogLine("trace").s("fn", "group_button").i("x", x).i("y", y)
                .i("width", width).i("height", height).i("panel_y", squads->getCoord().top));
            button = created;
        }
        button->setCoord(x, y, width, height);
        // SquadAutonomy's default BtnFontSize. It reapplies it as it goes; set
        // once, ours did not stay that size.
        if (MyGUI::Button* text = button->castType<MyGUI::Button>(false))
            text->setFontHeight(12);
        button->setVisible(true);
    }

    void (*mainLoop_orig)(GameWorld*, float);
    void mainLoop_hook(GameWorld* self, float time)
    {
        mainLoop_orig(self, time);
        sparlog::flush();
        game::frame(time);
        checkRightRelease(); // before the button can be hidden
        updateButton();
        updateGroupButton();
        updateMarks();
    }
}

void installUi()
{
    installHook("GameWorld::mainLoop", &GameWorld::_NV_mainLoop_GPUSensitiveStuff,
        mainLoop_hook, &mainLoop_orig);
}
