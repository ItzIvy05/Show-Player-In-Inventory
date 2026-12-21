#pragma once

namespace Settings
{
    // the smallest the item card and preview can be sized to. at nothing they can't be brought back
    inline constexpr float MIN_ITEM_SCALE = 0.01f;

    //default setting values
    struct Values
    {
        bool enabled           = true;
        bool animateCharacter  = true;
        bool separatePose      = false;  // a graph of their own in menus, so the world one carries on after (see MenuPose)
        bool turnCharacter     = false;
        bool rememberCamera    = false;  // the inventory and magic menus open on the camera as last left
        bool rememberFacing    = false;  // and with the character turned as they were
        bool hideObstructions  = true;
        bool sneakVignette     = true;
        bool upperBody         = false;
        bool cameraControls    = true;
        bool tutorialSeen      = false;

        // the menus your character's shown in
        bool showInventory     = true;
        bool showMagic         = true;
        bool showContainers    = true;  // chests and bodies
        bool showFollowers     = true;  // a follower's inventory, which shows them
        bool showGifts         = true;  // giving someone a gift, which shows them
        bool showPickpocket    = true;
        bool showBooks         = true;  // a book, note or letter read in the world. one read from an item menu shows over that menu
        bool showBarter        = true;
        bool showMerchant      = true;  // in barter, the merchant rather than the player
        bool showCrafting      = true;
        bool showInCombat      = true;  // in any of them while in combat
        bool turnOnStop        = true;
        bool previewSpell      = true;  // in the magic menu, the hovered spell held in the character's hand

        // the item card, 3D item preview, and open 3D book, in the movie's pixels (positive right and up) and as a scale, 0 and 1 leaving them as they are
        float itemCardX        = 0.0f;
        float itemCardY        = 0.0f;
        float itemCardScale    = 1.0f;
        float itemPreviewX     = 0.0f;
        float itemPreviewY     = 0.0f;
        float itemPreviewScale = 1.0f;
        float benchLabelX      = 0.0f;  // crafting bench's description, which we replace with the item craft requirements
        float benchLabelY      = 0.0f;
        float bookX            = 0.0f;
        float bookY            = 0.0f;
        float bookScale        = 1.0f;

        // how much the player's moved horizontally and vertically from the default framing
        float frameShift       = 0.0f;
        float frameShiftY      = 0.0f;

        // the field of view framed menus open at, narrower than the game's so the player isn't stretched at the screen's edge
        float startFov         = 50.0f;

        // degrees the framed view looks down on the player from, up with less than 0
        float tilt             = 0.0f;

        // the open 3D book is moved away from the player when reading from an item menu
        bool autoAdjustBook    = true;

        // the card and 3D item are placed and sized for the screen's shape, which their sliders nudge them from
        bool autoAdjust        = true;
        bool autoAdjustOwn     = false;  // on themed layouts
        bool hideSpell3D       = true;   // and with it, the magic menu's 3D spell while the player holds it up, on a narrow screen

        // with Apparel Preview, the card and 3D item are hidden while a piece is previewed on the player
        bool hideAppPrevItems  = false;

        // the item card and 3D item kept hidden, in the inventory (and the other item menus), and the magic menu
        bool hideCardItems     = false;
        bool hideCardMagic     = false;
        bool hidePreviewItems  = false;
        bool hidePreviewMagic  = false;

        // the item menus' card spot as last laid out, on a screen of this shape, for a bench opened before any item menu
        float spotAspect       = 0.0f;
        float cardSpotX        = 0.0f;
        float cardSpotTop      = 0.0f;
        float cardSpotWidth    = 0.0f;

        int version = 0;  // the settings' version, see VERSION in Settings.cpp
    };

    // as they stand, kept in FUCK's settings for this plugin (Data/FUCKs/ShowPlayerInInventory)
    inline Values values;

    void SetDefaults();
    void Load();
    void Save();
    [[nodiscard]] bool IsWatchedMenu(std::string_view menuName);

    // a menu the player could be shown in, ticked or not, so a tick takes effect while it's open. a book over an item menu is that menu's
    [[nodiscard]] bool IsShowableMenu(std::string_view menuName);

    // the staff enchanting mod's crafting menu, which is a class of its own
    inline constexpr std::string_view STAFF_CRAFTING_MENU = "StaffCraftingMenu";

    // whether it's the game's crafting menu or the staff enchanting mod's
    [[nodiscard]] bool IsCraftingMenu(std::string_view menuName);

    // hiding the card and 3D item during Apparel Preview, only on screens up to 16:9, where they cover the piece
    [[nodiscard]] bool CanHideApparelPreviewItems();

    // the follower whose inventory is open, shown in the player's place, or nullptr
    [[nodiscard]] RE::Actor* GetFollower();
    [[nodiscard]] RE::Actor* GetGiftRecipient();

    // whoever's being pickpocketed, shown in the player's place, or nullptr
    [[nodiscard]] RE::Actor* GetPickpocketed();

    // a mannequin, which opens its inventory as a follower does. framed like one, but left in its pose: not turned or animated
    [[nodiscard]] bool IsManakin(const RE::Actor* actor);

    // whether GoToBed is installed, which lies the player down in a bed. without it a bed goes straight to the sleep menu
    [[nodiscard]] bool CanLieDown();
}
