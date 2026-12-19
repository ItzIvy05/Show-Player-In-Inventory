#include "EventProcessor.h"

#include "ItemDisplay.h"
#include "MenuCamera.h"
#include "Settings.h"

namespace
{
    std::atomic_bool blurClearQueued = false;

    // the item menu a book's framed over on its own, with nobody shown there, taken back as the book closes
    std::string underBook;

    // the menu's blur taken away, given back if the one shown goes while the menu stays open (the mod turned off)
    std::uint32_t blurCleared = 0;

    // only while someone is shown, so a menu with the mod off, or one it couldn't start in (mid sit-down, the free or furniture camera), keeps its blur
    void ClearVanillaMenuBlur()
    {
        if (!MenuCamera::GetSingleton()->IsActive()) {
            return;
        }

        auto* blur = RE::UIBlurManager::GetSingleton();
        while (blur->blurCount > 0) {
            blur->DecrementBlurCount();
            ++blurCleared;
        }
    }

    void RestoreVanillaMenuBlur()
    {
        auto* blur = RE::UIBlurManager::GetSingleton();
        for (; blurCleared > 0; --blurCleared) {
            blur->IncrementBlurCount();
        }
    }

    void QueueVanillaMenuBlurClear()
    {
        ClearVanillaMenuBlur();

        bool expected = false;
        if (!blurClearQueued.compare_exchange_strong(expected, true)) {
            return;
        }

        SKSE::GetTaskInterface()->AddUITask([] {
            ClearVanillaMenuBlur();
            blurClearQueued.store(false);
        });
    }
}

void EventProcessor::Register()
{
    listener = FUCK::MenuEventListener([this](const char* menuName, bool opening) {
        if (menuName) {
            OnMenu(menuName, opening);
        }
    });
    windowListener = FUCK::WindowEventListener([this](const char* pluginName, const char* windowId, bool opening) {
        if (pluginName && windowId && std::string_view(pluginName) == "Fitting Room" && std::string_view(windowId) == "OutfitSlotsEditor") {
            fittingRoomOpen = opening;
        }
    });
}

void EventProcessor::OnMenu(std::string_view menuName, bool opening)
{
    if (opening) {
        MenuCamera::HookMenu(menuName);
        ItemDisplay::OnMenuOpen(menuName);
    }

    if (menuName == RE::TweenMenu::MENU_NAME) {
        tweenOpen = opening;
        MenuCamera::GetSingleton()->SetCacheFrozen(tweenOpen || menuOpen);
    }

    if (menuOpen) {
        QueueVanillaMenuBlurClear();
    }

    // before the camera starts for one read in the world, so it's framed for the book from the first frame, and never with Books off
    if (menuName == RE::BookMenu::MENU_NAME) {
        MenuCamera::GetSingleton()->SetReadingBook(opening && Settings::values.showBooks);
    }

    // every menu it could show the player in, ticked or not, so ticking or unticking it there takes effect at once
    if (opening) {
        // a book read from an item menu closes that menu first and opens it again once the book's put away, so the camera it's showing
        // carries on through the book, whatever Books is set to, as that's only for one read out in the world
        if (menuName == RE::BookMenu::MENU_NAME && !menuOpen && MenuCamera::GetSingleton()->IsActive()) {
            menuOpen = true;
            bookOverMenu = true;
            activeMenu = menuName;
            return;
        }

        // and one opened over an item menu that stays open shows over that menu's camera, or with none there, is framed as one in the world
        if (menuOpen && menuName == RE::BookMenu::MENU_NAME) {
            if (!MenuCamera::GetSingleton()->IsActive()) {
                underBook  = activeMenu;
                activeMenu = menuName;
                ApplyLiveSettings();
            }
            return;
        }
        if (!Settings::IsShowableMenu(menuName)) {
            return;
        }

        menuOpen = true;
        blurCleared = 0;
        MenuCamera::GetSingleton()->SetCacheFrozen(true);
        activeMenu = menuName;
        ApplyLiveSettings();
        return;
    }

    if (menuOpen && menuName == activeMenu) {
        if (!underBook.empty()) {
            activeMenu = std::exchange(underBook, {});
            if (RE::UI::GetSingleton()->IsMenuOpen(activeMenu)) {
                ApplyLiveSettings();
                return;
            }
        }
        menuOpen = false;
        blurCleared = 0;  // the closing menu takes its own blur away, so there's nothing to give back
        QueueStop(std::exchange(bookOverMenu, false) ? BOOK_REOPEN_FRAMES : 1);
        QueueVanillaMenuBlurClear();
    }
}

// a frame or two late, so switching straight to another watched menu (inventory to magic) keeps the camera rather than snapping back and setting up again
void EventProcessor::QueueStop(int frames)
{
    StopAfter(++stopGeneration, frames);
}

void EventProcessor::StopAfter(std::uint32_t generation, int frames)
{
    SKSE::GetTaskInterface()->AddUITask([this, generation, frames] {
        if (generation != stopGeneration || menuOpen) {
            return;
        }
        if (frames > 0) {
            StopAfter(generation, frames - 1);
            return;
        }

        MenuCamera::GetSingleton()->Stop();
        MenuCamera::GetSingleton()->SetCacheFrozen(tweenOpen);
        MenuCamera::GetSingleton()->UpdateSpellHiding();
    });
}

void EventProcessor::ApplyLiveSettings()
{
    if (!menuOpen) {
        return;
    }

    if (Settings::values.enabled && Settings::IsWatchedMenu(activeMenu)) {
        MenuCamera::GetSingleton()->Start(activeMenu);
        QueueVanillaMenuBlurClear();
    } else {
        MenuCamera::GetSingleton()->Stop();
        RestoreVanillaMenuBlur();
    }

    // the 3D spell back where nobody's shown after all
    MenuCamera::GetSingleton()->UpdateSpellHiding();
}
