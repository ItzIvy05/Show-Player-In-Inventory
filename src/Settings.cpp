#include "Settings.h"

namespace
{
    // raised when a release should start everyone's settings afresh. 3 is 3.0.0, which reworked them
    constexpr int  VERSION = 3;
    constexpr auto SECTION = "General";

    // the settings and their ini keys. defaults come from Values, and only values that differ are written
    const FUCK::INI::Fields<Settings::Values> FIELDS{ SECTION, {
        { "bEnable",           &Settings::Values::enabled },
        { "bAnimateCharacter", &Settings::Values::animateCharacter },
        { "bSeparatePose",     &Settings::Values::separatePose },
        { "bTurnCharacter",    &Settings::Values::turnCharacter },
        { "bRememberCamera",   &Settings::Values::rememberCamera },
        { "bRememberFacing",   &Settings::Values::rememberFacing },
        { "bHideObstructions", &Settings::Values::hideObstructions },
        { "bSneakVignette",    &Settings::Values::sneakVignette },
        { "bUpperBody",        &Settings::Values::upperBody },
        { "bCameraControls",   &Settings::Values::cameraControls },
        { "bTutorialSeen",     &Settings::Values::tutorialSeen },
        { "bShowInventory",    &Settings::Values::showInventory },
        { "bShowMagic",        &Settings::Values::showMagic },
        { "bShowContainers",   &Settings::Values::showContainers },
        { "bShowFollowers",    &Settings::Values::showFollowers },
        { "bShowGifts",        &Settings::Values::showGifts },
        { "bShowPickpocket",   &Settings::Values::showPickpocket },
        { "bShowBooks",        &Settings::Values::showBooks },
        { "bShowBarter",       &Settings::Values::showBarter },
        { "bShowMerchant",     &Settings::Values::showMerchant },
        { "bShowCrafting",     &Settings::Values::showCrafting },
        { "bShowInCombat",     &Settings::Values::showInCombat },
        { "bTurnOnStop",       &Settings::Values::turnOnStop },
        { "bPreviewSpell",     &Settings::Values::previewSpell },
        { "fItemCardX",        &Settings::Values::itemCardX },
        { "fItemCardY",        &Settings::Values::itemCardY },
        { "fItemCardScale",    &Settings::Values::itemCardScale },
        { "fItemPreviewX",     &Settings::Values::itemPreviewX },
        { "fItemPreviewY",     &Settings::Values::itemPreviewY },
        { "fItemPreviewScale", &Settings::Values::itemPreviewScale },
        { "fBenchLabelX",      &Settings::Values::benchLabelX },
        { "fBookX",            &Settings::Values::bookX },
        { "fBookY",            &Settings::Values::bookY },
        { "fBookScale",        &Settings::Values::bookScale },
        { "bAutoAdjustBook",   &Settings::Values::autoAdjustBook },
        { "bAutoAdjust",       &Settings::Values::autoAdjust },
        { "bAutoAdjustOwn",    &Settings::Values::autoAdjustOwn },
        { "bHideAppPrevItems", &Settings::Values::hideAppPrevItems },
        { "bHideCardItems",    &Settings::Values::hideCardItems },
        { "bHideCardMagic",    &Settings::Values::hideCardMagic },
        { "bHideCardCrafting", &Settings::Values::hideCardCrafting },
        { "bHide3DItems",      &Settings::Values::hidePreviewItems },
        { "bHide3DMagic",      &Settings::Values::hidePreviewMagic },
        { "bHide3DCrafting",   &Settings::Values::hidePreviewCrafting },
        { "fFrameShift",       &Settings::Values::frameShift },
        { "fFrameShiftY",      &Settings::Values::frameShiftY },
        { "fStartFov",         &Settings::Values::startFov },
        { "fTilt",             &Settings::Values::tilt },
        { "fSpotAspect",       &Settings::Values::spotAspect },
        { "fCardSpotX",        &Settings::Values::cardSpotX },
        { "fCardSpotTop",      &Settings::Values::cardSpotTop },
        { "fCardSpotWidth",    &Settings::Values::cardSpotWidth },
        { "iVersion",          &Settings::Values::version },
    } };

    FUCK::PluginSettings& GetINI()
    {
        static FUCK::PluginSettings ini;
        return ini;
    }
}

namespace Settings
{
    void SetDefaults()
    {
        // the tutorial has been seen either way, and the version and the item menus' spots stay
        const Values kept = values;
        values = {};
        values.version        = VERSION;
        values.tutorialSeen   = kept.tutorialSeen;
        values.spotAspect     = kept.spotAspect;
        values.cardSpotX      = kept.cardSpotX;
        values.cardSpotTop    = kept.cardSpotTop;
        values.cardSpotWidth  = kept.cardSpotWidth;
    }

    // the card and 3D item hidden in every menu at once, from before each menu had its own
    void LoadItemHiding()
    {
        bool found = false;
        GetINI().Load([&found](CSimpleIniA& ini) {
            found = ini.GetValue(SECTION, "bHideItemCard") || ini.GetValue(SECTION, "bHideItemPreview");
        });
        if (!found) {
            return;
        }

        GetINI().Save([](CSimpleIniA& ini) {
            const auto take = [&ini](const char* key, bool& items, bool& magic, bool& crafting) {
                if (ini.GetBoolValue(SECTION, key, false)) {
                    items    = true;
                    magic    = true;
                    crafting = true;
                }
                ini.Delete(SECTION, key);
            };
            take("bHideItemCard", values.hideCardItems, values.hideCardMagic, values.hideCardCrafting);
            take("bHideItemPreview", values.hidePreviewItems, values.hidePreviewMagic, values.hidePreviewCrafting);
        });
        Save();
    }

    // settings from an older version are cleared
    void Load()
    {
        GetINI().Load(FIELDS, values);
        if (values.version >= VERSION) {
            LoadItemHiding();
            return;
        }

        GetINI().Save([](CSimpleIniA& ini) { ini.Delete(SECTION, nullptr); });
        values = {};
        GetINI().Load(FIELDS, values);
        values.version = VERSION;
        Save();
    }

    // only what differs from the defaults is written
    void Save()
    {
        GetINI().Save(FIELDS, values);
    }

    bool IsWatchedMenu(std::string_view menuName)
    {
        if (menuName == RE::InventoryMenu::MENU_NAME) {
            return values.showInventory;
        }
        if (menuName == RE::MagicMenu::MENU_NAME) {
            return values.showMagic;
        }
        if (menuName == RE::BarterMenu::MENU_NAME) {
            return values.showBarter;
        }
        if (IsCraftingMenu(menuName)) {
            return values.showCrafting;
        }
        if (menuName == RE::BookMenu::MENU_NAME) {
            return values.showBooks;
        }
        // whoever the gift's for, as with a follower's inventory
        if (menuName == RE::GiftMenu::MENU_NAME) {
            return values.showGifts && GetGiftRecipient();
        }

        // chests, bodies and other containers, and a living actor's inventory when it's a follower's or being pickpocketed. anyone else's (a
        // mod opening it) is left alone
        if (menuName == RE::ContainerMenu::MENU_NAME) {
            const auto target = RE::TESObjectREFR::LookupByHandle(RE::ContainerMenu::GetTargetRefHandle());
            if (!target) {
                return false;
            }

            const auto* actor = target->As<RE::Actor>();
            if (!actor || actor->IsDead()) {
                return values.showContainers;
            }
            if (GetFollower()) {
                return values.showFollowers;
            }
            return GetPickpocketed() && values.showPickpocket;
        }

        return false;
    }

    bool IsShowableMenu(std::string_view menuName)
    {
        return menuName == RE::InventoryMenu::MENU_NAME || menuName == RE::MagicMenu::MENU_NAME || menuName == RE::BarterMenu::MENU_NAME ||
               menuName == RE::ContainerMenu::MENU_NAME || menuName == RE::GiftMenu::MENU_NAME || menuName == RE::BookMenu::MENU_NAME ||
               IsCraftingMenu(menuName);
    }

    bool IsCraftingMenu(std::string_view menuName)
    {
        return menuName == RE::CraftingMenu::MENU_NAME || menuName == STAFF_CRAFTING_MENU;
    }

    bool CanHideApparelPreviewItems()
    {
        const auto size = FUCK::GetDisplaySize();
        return size.y > 0.0f && size.x / size.y <= 16.0f / 9.0f + 0.001f;
    }

    bool CanLieDown()
    {
        static const bool installed = GetModuleHandleW(L"GoToBed.dll") != nullptr;
        return installed;
    }

    // the living actor whose inventory the container menu has open in this mode, or nullptr
    RE::Actor* GetContainerActor(RE::ContainerMenu::ContainerMode mode)
    {
        const auto target = RE::TESObjectREFR::LookupByHandle(RE::ContainerMenu::GetTargetRefHandle());
        auto* actor = target ? target->As<RE::Actor>() : nullptr;
        if (!actor || actor->IsDead() || RE::ContainerMenu::GetContainerMode() != mode) {
            return nullptr;
        }

        return actor;
    }

    // the container menu's NPC mode is a follower's "let's trade", or a mod opening someone's inventory. bodies and pickpocketing have modes of their own
    RE::Actor* GetFollower()
    {
        return GetContainerActor(RE::ContainerMenu::ContainerMode::kNPCMode);
    }

    // the gift menu opens from a conversation, so the one given to is who's being talked to, living and built
    RE::Actor* GetGiftRecipient()
    {
        auto* ui = RE::UI::GetSingleton();
        if (!ui || !ui->IsMenuOpen(RE::GiftMenu::MENU_NAME)) {
            return nullptr;
        }
        auto* topics = RE::MenuTopicManager::GetSingleton();
        auto ref = topics ? topics->speaker.get() : RE::NiPointer<RE::TESObjectREFR>{};
        if (!ref && topics) {
            ref = topics->lastSpeaker.get();
        }
        auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
        return actor && !actor->IsDead() && actor->Get3D(false) ? actor : nullptr;
    }

    RE::Actor* GetPickpocketed()
    {
        return GetContainerActor(RE::ContainerMenu::ContainerMode::kPickpocket);
    }

    bool IsManakin(const RE::Actor* actor)
    {
        constexpr RE::FormID MANAKIN_RACE = 0x0010760A;  // Skyrim.esm's ManakinRace
        const auto* race = actor ? actor->GetRace() : nullptr;
        return race && race->GetFormID() == MANAKIN_RACE;
    }
}
