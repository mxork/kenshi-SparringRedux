// A yellow "S" in the upper right corner of a sparring character's portrait.
//
// The game redraws a portrait cell only when its contents change, so the redraw
// hook just attaches a hidden label that remembers whose cell it is, and the
// main loop shows or hides the labels. Nothing is kept outside the widgets, so
// there is nothing to dangle when the game destroys them.
#include "Config.h"
#include "Game.h"
#include "Hook.h"
#include "Settings.h"

#include <kenshi/Character.h>
#include <kenshi/GameWorld.h>
#include <kenshi/Globals.h>
#include <kenshi/gui/ForgottenGUI.h>
#include <kenshi/gui/MainBarGUI.h>
#include <kenshi/gui/PortraitManager.h>
#include <kenshi/util/hand.h>

#include <mygui/MyGUI_Gui.h>
#include <mygui/MyGUI_ImageBox.h>
#include <mygui/MyGUI_TabControl.h>
#include <mygui/MyGUI_TextBox.h>

#include <windows.h>

#include <algorithm>

namespace
{
    const char* const MARK = "SparringReduxMark";
    const DWORD REFRESH_MS = 200;

    bool sparring(const hand& who)
    {
        Character* c = who.isValid() ? who.getCharacter() : NULL;
        game::Info info;
        return g_settings.portraitMark && c && game::lookup(c, info);
    }

    void (*update_orig)(PortraitMainCellView*, const MyGUI::IBDrawItemInfo&, PortraitData*);
    void update_hook(PortraitMainCellView* self, const MyGUI::IBDrawItemInfo& drawn,
        PortraitData* data)
    {
        update_orig(self, drawn, data);

        MyGUI::ImageBox* portrait = self->imagePortrait;
        MyGUI::Widget* parent = portrait ? portrait->getParent() : NULL;
        if (!parent)
            return;
        MyGUI::Widget* found = parent->findWidget(MARK);
        MyGUI::TextBox* mark = found ? found->castType<MyGUI::TextBox>(false) : NULL;
        if (!mark)
        {
            // made after the portrait's other layers, so drawn above them
            mark = parent->createWidget<MyGUI::TextBox>("Kenshi_TextboxStandardText",
                0, 0, 1, 1, MyGUI::Align::Default, MARK);
            mark->setCaption("S");
            mark->setTextColour(MyGUI::Colour(1.0f, 0.9f, 0.0f));
            mark->setTextShadow(true);
            mark->setTextShadowColour(MyGUI::Colour::Black);
            mark->setTextAlign(MyGUI::Align::Center);
            mark->setNeedMouseFocus(false); // clicks go to the portrait
        }
        MyGUI::IntCoord at = portrait->getCoord();
        int size = std::max(16, at.width / 3);
        // The letter is centred in its box. Move the box past the corner by half
        // the margin round the letter, which halves its distance to the corner.
        mark->setCoord(at.left + at.width - size, at.top, size, size);
        MyGUI::IntSize letter = mark->getTextSize();
        int right = std::max(0, size - letter.width) / 4;
        int up = std::max(0, size - letter.height) / 4;
        mark->setCoord(at.left + at.width - size + right, at.top - up, size, size);
        mark->setUserData(hand(self->characterHandle));
        mark->setVisible(sparring(self->characterHandle));
        sparlog::trace("mark_made", LogLine("trace").s("fn", "mark_made")
            .i("width", at.width).i("height", at.height).i("size", size)
            .i("right", right).i("up", up));
    }

    void refresh(MyGUI::Widget* widget, int& marks, int& shown);

    void refreshChildren(MyGUI::Widget* widget, int& marks, int& shown)
    {
        for (size_t i = 0; i < widget->getChildCount(); ++i)
            refresh(widget->getChildAt(i), marks, shown);
    }

    void refresh(MyGUI::Widget* widget, int& marks, int& shown)
    {
        if (widget->getName() == MARK)
        {
            const hand* who = widget->getUserData<hand>(false);
            bool show = who && sparring(*who);
            widget->setVisible(show);
            ++marks;
            shown += show ? 1 : 0;
            return;
        }
        refreshChildren(widget, marks, shown);
        // widgets made inside a skinned widget hang off its client area
        MyGUI::Widget* client = widget->getClientWidget();
        if (client && client != widget)
            refreshChildren(client, marks, shown);
        MyGUI::TabControl* tabs = widget->castType<MyGUI::TabControl>(false);
        if (tabs)
            for (size_t i = 0; i < tabs->getItemCount(); ++i)
                refresh(tabs->getItemAt(i), marks, shown);
    }
}

void updateMarks()
{
    static DWORD last = 0;
    DWORD now = GetTickCount();
    if (now - last < REFRESH_MS)
        return;
    last = now;
    if (!ou || !ou->player || !gui || !gui->mainbar)
        return;
    MyGUI::Widget* squads = gui->mainbar->portraitsTabPanel;
    MyGUI::Widget* root = squads ? squads->getParent() : NULL;
    if (!root)
        return;
    int marks = 0, shown = 0;
    refresh(root, marks, shown);
    // none found while portraits exist would mean they are somewhere else
    sparlog::trace(shown ? "marks_shown" : "marks_hidden",
        LogLine("trace").s("fn", "marks").i("found", marks).i("shown", shown));
}

void installMark()
{
    installHook("PortraitMainCellView::update", &PortraitMainCellView::update,
        update_hook, &update_orig);
}
