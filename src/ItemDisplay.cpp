#include "ItemDisplay.h"
#include "MenuCamera.h"
#include "Settings.h"

namespace
{
    // the preview's offsets are in the movie's pixels, as the card's are. one unit of the game's preview position is 8 of them at 1280x720
    constexpr float PIXELS_PER_UNIT = 8.0f;

    // each thing moved here is kept as last set. anything else found there is the menu's own placement (a new menu, SkyUI placing it, a
    // load), taken as the new base, so the offsets always go on top of wherever the menu or another mod puts it

    struct Rect
    {
        float left   = 0.0f;
        float top    = 0.0f;
        float right  = 0.0f;
        float bottom = 0.0f;
    };

    struct Card
    {
        RE::GFxMovieView* view = nullptr;
        bool  placed    = false;
        float baseX     =   0.0f;
        float baseY     =   0.0f;
        float baseScale = 100.0f;
        float x         =   0.0f;
        float y         =   0.0f;
        float scale     = 100.0f;

        // its shape: its middle and top from its origin and its width, each per 1% of its size, and its parent's shift on the menu.
        // measured when it's placed and again once the menu's laid out, not every frame, as its bounds change with the item shown
        bool  hasCentre    = false;
        float centreOffset = 0.0f;
        float topOffset    = 0.0f;
        float bottomOffset = 0.0f;
        float width        = 0.0f;
        float parentShift  = 0.0f;
        float parentShiftY = 0.0f;

        bool  spotTaken    = false;  // its base noted as the item menus' spot, once the menu's laid out
        bool  onSpot       = false;  // a bench's, put on that spot
    };

    struct Value
    {
        bool  valid = false;
        float base  = 0.0f;
        float last  = 0.0f;
    };

    Card card;

    float labelBaseX = NAN;  // where the menu put a bench's description
    float labelBaseY = NAN;
    bool  requirementsShown = false;  // and whether an item's requirements have taken its place

    // where the menu put them, and where they were last moved to, so they're put back when Auto-Adjustment's turned off
    struct Moved
    {
        bool  valid = false;
        float baseX = 0.0f;
        float baseY = 0.0f;
        float x     = 0.0f;
        float y     = 0.0f;
    };
    Moved requirementsMoved;
    bool  requirementsFade = false;  // once moved, they no longer fade with the card on their own
    bool  areaRaised       = false;  // the rotation area lifted to the top of the menu

    // the card's spot in the item menus as they lay it out, before the offsets, which with Auto-Adjustment a bench's card is put on so
    // it sits, and the sliders place it, the same everywhere
    struct CardSpot
    {
        bool valid    = false;
        float centreX = 0.0f;
        float top     = 0.0f;
        float width   = 0.0f;
    };

    CardSpot itemMenuCard;

    // whether the menu's layout is stock enough for Auto-Adjustment. a bench goes by the last item menu's
    enum class Layout { kUnknown, kStock, kOwn };
    Layout menuLayout = Layout::kUnknown;
    Layout itemLayout = Layout::kStock;

    // the game's preview settings, read as an item loads, and its preview manager's own copy for the menu open
    enum Axis { kX, kZ, kScale };
    struct PreviewSetting
    {
        const char* name;
        Axis axis;
        Value value;
    };

    std::array<PreviewSetting, 12> previewSettings{ {
        { "fInventory3DItemPosX:Interface", kX },
        { "fInventory3DItemPosXWide:Interface", kX },
        { "fMagic3DItemPosX:Interface", kX },
        { "fMagic3DItemPosXWide:Interface", kX },
        { "fInventory3DItemPosZ:Interface", kZ },
        { "fInventory3DItemPosZWide:Interface", kZ },
        { "fMagic3DItemPosZ:Interface", kZ },
        { "fMagic3DItemPosZWide:Interface", kZ },
        { "fInventory3DItemPosScale:Interface", kScale },
        { "fInventory3DItemPosScaleWide:Interface", kScale },
        { "fMagic3DItemPosScale:Interface", kScale },
        { "fMagic3DItemPosScaleWide:Interface", kScale },
    } };
    std::array<Value, 6> managerValues;  // itemPos x and z, itemScale, and their copies

    // the game's own settings for where books open and how close they sit (closer is bigger). we set these before one opens so the game
    // animates it straight to our spot, as moving it ourselves afterwards makes it visibly jump
    Value bookWidthSetting;
    Value bookHeightSetting;
    Value bookDistanceSetting;
    Value noteDistanceSetting;
    float bookSetScale    = 1.0f;
    float openedBookPctX  = 0.5f;
    float openedBookPctY  = 0.445f;
    float openedBookScale = 1.0f;

    struct OpenBookModel
    {
        RE::NiAVObject* node = nullptr;
        RE::NiPoint3    basePos{};
        RE::NiPoint3    lastSetPos{};
        float           baseScale    = 1.0f;
        float           lastSetScale = 1.0f;
    };
    OpenBookModel openBook;

    bool GetNumber(const RE::GFxValue& clip, const char* member, float& out)
    {
        RE::GFxValue value;
        if (!clip.GetMember(member, &value) || !value.IsNumber()) {
            return false;
        }
        out = static_cast<float>(value.GetNumber());
        return true;
    }

    // takes a new base if the value isn't what was last set, then sets the value from that base with `to`. false if nothing changed
    template <class To>
    bool Apply(float& current, Value& value, To&& to)
    {
        if (!value.valid || current != value.last) {
            value = { true, current, current };
        }
        const float target = to(value.base);
        if (target == current) {
            return false;
        }
        current = target;
        value.last = target;
        return true;
    }

    // the sizes as used, never lower than the smallest: at nothing the card's clip is left unplaceable and the loaded models can't be
    // sized back up, and a saved or typed-in zero would do the same
    float CardScale()
    {
        return std::max(Settings::values.itemCardScale, Settings::MIN_ITEM_SCALE);
    }

    float PreviewScale()
    {
        return std::max(Settings::values.itemPreviewScale, Settings::MIN_ITEM_SCALE);
    }

    float BookScale()
    {
        return std::max(Settings::values.bookScale, Settings::MIN_ITEM_SCALE);
    }

    // the menu's size on screen, from the last time it was read
    float visibleWidth  = 0.0f;
    float visibleHeight = 0.0f;

    // the screen's shape, taken from the menu once it's been read, because the display's size can misread while alt-tabbed
    float Aspect()
    {
        if (visibleWidth > 0.0f && visibleHeight > 0.0f) {
            return visibleWidth / visibleHeight;
        }
        const ImVec2 display = FUCK::GetDisplaySize();
        return display.y > 0.0f ? display.x / display.y : 0.0f;
    }

    float Lerp(float a, float b, float t)
    {
        return a + t * (b - a);
    }

    // Auto-Adjustment: where the card and preview go for each screen shape, blended between the rows below. positions across are in the
    // movie's pixels from the middle of the screen, with the movie 720 high

    // how much of the screen's width one unit of the preview's position covers. it's the same on any screen shape, and a unit up covers
    // the same number of pixels
    constexpr float PREVIEW_SHARE_PER_UNIT = 0.00623f;

    // positions based on the default ini value, fInventory3DItemPosYWide
    constexpr float AUTO_DEPTH = -500.0f;

    // the magic menu's preview, lower than the item menus', as its spells sit higher, in the game's units
    constexpr float AUTO_MAGIC_DROP = 4.0f;

    struct AutoLayout
    {
        float aspect;
        float cardX;         // the card's middle, right of the screen's
        float previewX;      // the preview's
        float previewZ;      // the preview's height, in the game's units
        float previewScale;  // and size
    };

    // 21:9 is 43:18 (3440x1440)
    constexpr std::array<AutoLayout, 3> AUTO_LAYOUTS{ {
        // aspect        card    preview height size
        { 16.0f / 9.0f,  290.0f, 290.0f, 14.0f, 1.80f },
        { 43.0f / 18.0f, 570.0f, 565.0f, 12.0f, 1.50f },
        { 32.0f / 9.0f,  720.0f, 720.0f,  8.0f, 0.85f },
    } };

    // the menu shown now, and whether its setting shows someone. with nobody, it's laid out as at 16:9, without the sliders, which place
    // things round whoever's shown
    std::string_view shownMenu;
    bool             menuShown = true;

    std::string_view MenuOf(RE::GFxMovieView* view)
    {
        auto* ui = RE::UI::GetSingleton();
        for (const std::string_view name : { RE::InventoryMenu::MENU_NAME, RE::MagicMenu::MENU_NAME, RE::BarterMenu::MENU_NAME,
                 RE::ContainerMenu::MENU_NAME, RE::GiftMenu::MENU_NAME, RE::CraftingMenu::MENU_NAME, Settings::STAFF_CRAFTING_MENU }) {
            if (const auto menu = ui ? ui->GetMenu(name) : nullptr; menu && menu->uiMovie.get() == view) {
                return name;
            }
        }
        return {};
    }

    AutoLayout GetAutoLayout()
    {
        const float aspect = Aspect();
        if (!menuShown || aspect <= AUTO_LAYOUTS.front().aspect) {
            return AUTO_LAYOUTS.front();
        }
        for (std::size_t i = 1; i < AUTO_LAYOUTS.size(); ++i) {
            const auto& low  = AUTO_LAYOUTS[i - 1];
            const auto& high = AUTO_LAYOUTS[i];
            if (aspect <= high.aspect) {
                const float t = (aspect - low.aspect) / (high.aspect - low.aspect);
                return { aspect, Lerp(low.cardX, high.cardX, t), Lerp(low.previewX, high.previewX, t), Lerp(low.previewZ, high.previewZ, t),
                    Lerp(low.previewScale, high.previewScale, t) };
            }
        }
        return AUTO_LAYOUTS.back();
    }

    // the preview's position across in the game's units, where a lower x is further right
    float AutoPreviewX(const AutoLayout& layout)
    {
        const float width = visibleWidth > 0.0f ? visibleWidth : 720.0f * Aspect();  // a 720 high movie until it's found
        return width > 0.0f ? -layout.previewX / (PREVIEW_SHARE_PER_UNIT * width) : 0.0f;
    }

    // the open book goes leftwards into the list area, clear of the character on the right, framed further right while a book's open
    // (MenuCamera). how far left of where the game puts it, in the movie's pixels as the sliders are, and its size. from 21:9 up, further
    // and larger, as there's the room, blended between
    struct BookSpot
    {
        float x;
        float scale;
    };

    BookSpot AutoBookSpot()
    {
        constexpr BookSpot NORMAL{ -215.0f, 1.0f };
        constexpr BookSpot WIDE{ -350.0f, 1.2f };

        const float t = std::clamp((Aspect() - 16.0f / 9.0f) / (43.0f / 18.0f - 16.0f / 9.0f), 0.0f, 1.0f);
        return { Lerp(NORMAL.x, WIDE.x, t), Lerp(NORMAL.scale, WIDE.scale, t) };
    }

    void GetBookTargets(float& outPctX, float& outPctY, float& outScale, float basePctX, float basePctY)
    {
        const auto& values = Settings::values;
        // without Auto-Adjust, or with Books off, where the game puts it, read in the world or from a menu. with it, the layout's place,
        // nudged by the sliders
        if (!values.enabled || !values.autoAdjustBook || !values.showBooks) {
            outPctX  = basePctX;
            outPctY  = basePctY;
            outScale = 1.0f;
            return;
        }
        const float aspect = Aspect();
        const float width  = visibleWidth > 0.0f ? visibleWidth : 720.0f * (aspect > 0.0f ? aspect : 16.0f / 9.0f);
        const auto  spot   = AutoBookSpot();
        outPctX  = width > 0.0f ? std::clamp(basePctX + (spot.x + values.bookX) / width, 0.0f, 1.0f) : basePctX;
        outPctY  = std::clamp(basePctY - values.bookY / 720.0f, 0.05f, 0.95f);
        outScale = spot.scale * BookScale();
    }

    bool IsAutoAdjust()
    {
        const auto& values = Settings::values;
        return menuLayout == Layout::kStock ? values.autoAdjust : menuLayout == Layout::kOwn && values.autoAdjustOwn;
    }

    bool IsCraftingMenu(RE::GFxMovieView* view)
    {
        RE::GFxValue bench;
        return view->GetVariable(&bench, "_root.Menu.ItemInfoHolder") && bench.IsDisplayObject();
    }

    // where a clip is drawn, in another clip's space
    bool GetBoundsIn(RE::GFxValue& clip, RE::GFxValue& space, Rect& out)
    {
        RE::GFxValue bounds;
        return clip.Invoke("getBounds", &bounds, &space, 1) && bounds.IsObject() && GetNumber(bounds, "xMin", out.left) &&
               GetNumber(bounds, "yMin", out.top) && GetNumber(bounds, "xMax", out.right) && GetNumber(bounds, "yMax", out.bottom) &&
               out.right > out.left;
    }

    // where a clip is drawn on the menu
    bool GetBounds(RE::GFxMovieView* view, RE::GFxValue& clip, Rect& out)
    {
        RE::GFxValue root;
        return view->GetVariable(&root, "_root") && GetBoundsIn(clip, root, out);
    }

    // how far a clip's parent shifts it across the menu. its bounds, or those of a part of it (shape) in its parent's space
    bool GetParentShift(RE::GFxMovieView* view, RE::GFxValue& clip, float& shift, Rect* inParent = nullptr, float* shiftY = nullptr,
        RE::GFxValue* shape = nullptr)
    {
        RE::GFxValue parent;
        Rect onMenu;
        Rect local;
        auto& of = shape ? *shape : clip;
        if (!clip.GetMember("_parent", &parent) || !parent.IsDisplayObject() || !GetBounds(view, of, onMenu) || !GetBoundsIn(of, parent, local)) {
            return false;
        }
        shift = onMenu.left - local.left;
        if (inParent) {
            *inParent = local;
        }
        if (shiftY) {
            *shiftY = onMenu.top - local.top;
        }
        return true;
    }

    bool GetBounds(RE::GFxMovieView* view, RE::GFxValue& clip, float& left, float& top, float& right)
    {
        Rect rect;
        if (!GetBounds(view, clip, rect)) {
            return false;
        }
        left  = rect.left;
        top   = rect.top;
        right = rect.right;
        return true;
    }

    // the card's left and right edges, from its background if it has a named one, as moreHUD can stretch the text past them
    bool GetCardSides(RE::GFxMovieView* view, float& left, float& right)
    {
        for (const char* path : { "_root.Menu.ItemInfoHolder.ItemInfo", "_root.Menu_mc.itemCard", "_root.Menu_mc.ItemCard_mc" }) {
            RE::GFxValue shown;
            if (!view->GetVariable(&shown, path) || !shown.IsDisplayObject()) {
                continue;
            }
            for (const char* name : { "background", "Enchanting_Background", "Enchanting_Slim_Background" }) {
                RE::GFxValue background;
                if (Rect rect; shown.GetMember(name, &background) && background.IsDisplayObject() && GetBounds(view, background, rect)) {
                    left  = rect.left;
                    right = rect.right;
                    return true;
                }
            }
        }
        return false;
    }

    // the menus' stage is 1280 wide, and its middle stays at 640 however wide the screen is
    constexpr float STAGE_MIDDLE = 640.0f;

    // how much wider a menu is drawn than its own pixels. a menu stretched to fill the screen ("exactFit", like the staff enchanting
    // mod's crafting menu) draws its 1280 across the whole width, and every other menu is 1. the spots, sliders and layout are all in
    // unstretched pixels, so positions across are divided by this
    float stretch = 1.0f;

    // reads the movie's visible area and the menu's stretch. a stretched menu's size isn't stored, as its shape isn't the screen's
    bool GetVisible(RE::GFxMovieView* view, Rect& out)
    {
        RE::GFxValue visible;
        float width;
        float height;
        if (!view->GetVariable(&visible, "Stage.visibleRect") || !visible.IsObject() || !GetNumber(visible, "x", out.left) ||
            !GetNumber(visible, "y", out.top) || !GetNumber(visible, "width", width) || !GetNumber(visible, "height", height) || width <= 0.0f ||
            height <= 0.0f) {
            return false;
        }
        out.right  = out.left + width;
        out.bottom = out.top + height;

        RE::GFxValue mode;
        if (view->GetVariable(&mode, "Stage.scaleMode") && mode.IsString() && std::string_view(mode.GetString()) == "exactFit") {
            stretch = Aspect() / (width / height);
            return true;
        }
        stretch       = 1.0f;
        visibleWidth  = width;
        visibleHeight = height;
        return true;
    }

    bool IsSkyUI(RE::GFxMovieView* view)
    {
        RE::GFxValue manager;
        return view->GetVariable(&manager, "_global.skyui.util.ConfigManager") && !manager.IsUndefined();
    }

    // SkyUI lays out the card and rotation area when its config loads, and sets _config just before
    bool IsSkyUIWaiting(RE::GFxMovieView* view)
    {
        RE::GFxValue config;
        return !(view->GetVariable(&config, "_root.Menu_mc._config") && config.IsObject()) &&
               !(view->GetVariable(&config, "_root.Menu._config") && config.IsObject());
    }

    // what SkyUI places (the card's holder), the vanilla menus' card, or the crafting menu's holder
    bool GetCard(RE::GFxMovieView* view, RE::GFxValue& clip)
    {
        RE::GFxValue skyui;
        if (view->GetVariable(&skyui, "_root.Menu_mc.itemCard") && skyui.IsDisplayObject() && skyui.GetMember("_parent", &clip) &&
            clip.IsDisplayObject()) {
            return true;
        }
        for (const char* path : { "_root.Menu_mc.ItemCard_mc", "_root.Menu.ItemInfoHolder" }) {
            if (view->GetVariable(&clip, path) && clip.IsDisplayObject()) {
                return true;
            }
        }
        return false;
    }

    // cropped to fill the screen (noBorder, Widescreen Scale Removed)
    bool IsCropped(RE::GFxMovieView* view)
    {
        RE::GFxValue mode;
        return view->GetVariable(&mode, "Stage.scaleMode") && mode.IsString() && std::string_view(mode.GetString()) == "noBorder";
    }

    // a layout that moves the card left of the screen's middle, or shrinks it well down, has its own place for it
    constexpr float STOCK_CARD_WIDTH = 428.5f;

    // with Auto-Adjustment, the room left between the card and the bar along the bottom, in the movie's pixels
    constexpr float AUTO_CARD_BAR_GAP  = 32.0f;
    constexpr float AUTO_FRAME_BAR_GAP = 10.0f;  // moreHUD's large card, which is taller
    constexpr float SMALLEST_CARD    = 0.6f;  // of the stock card's width

    Layout CheckLayout(RE::GFxMovieView* view)
    {
        static bool logged = false;
        const auto own = [](const char* why) {
            if (!logged && !Settings::values.autoAdjustOwn) {
                logger::info("[ItemDisplay] Auto-Adjustment is off by default here, as {}.", why);
                logged = true;
            }
            return Layout::kOwn;
        };
        if (IsCropped(view)) {
            return own("the menu is cropped to the screen");
        }

        RE::GFxValue clip;
        float cardX;
        float cardWidth;
        Rect  visible;
        if (!GetCard(view, clip) || !GetNumber(clip, "_x", cardX) || !GetNumber(clip, "_width", cardWidth) || !GetVisible(view, visible)) {
            return own("its card wasn't found");
        }

        if (cardX + cardWidth * 0.5f < (visible.left + visible.right) * 0.5f || cardWidth < STOCK_CARD_WIDTH * SMALLEST_CARD) {
            return own("the menu's layout has its own place for the card");
        }
        return Layout::kStock;
    }

    // whether this is the screen shape the spots were saved on. it's compared loosely because the settings file rounds the number, so
    // it never comes back exactly the same
    bool IsSpotAspect(float aspect)
    {
        return std::abs(Settings::values.spotAspect - aspect) < 0.001f;
    }

    // the item menus' card spot kept in the settings, so a bench opened before any item menu still has it. only on the screen they were
    // taken on, as the menus lay out by its shape
    void SaveSpots()
    {
        auto& values = Settings::values;
        const float aspect = Aspect();
        const bool same = IsSpotAspect(aspect) && values.cardSpotX == itemMenuCard.centreX && values.cardSpotTop == itemMenuCard.top &&
                          values.cardSpotWidth == itemMenuCard.width;
        if (same || !itemMenuCard.valid) {
            return;
        }
        values.spotAspect    = aspect;
        values.cardSpotX     = itemMenuCard.centreX;
        values.cardSpotTop   = itemMenuCard.top;
        values.cardSpotWidth = itemMenuCard.width;
        Settings::Save();
    }

    void LoadSpots()
    {
        const auto& values = Settings::values;
        if (values.spotAspect <= 0.0f || !IsSpotAspect(Aspect())) {
            return;
        }
        if (!itemMenuCard.valid && values.cardSpotWidth > 0.0f) {
            itemMenuCard = { true, values.cardSpotX, values.cardSpotTop, values.cardSpotWidth };
        }
    }

    // moreHUD Inventory Edition's large card. moreHUD puts its frame where the card's holder is as an item's selected, inside a container it
    // leaves alone. so the container makes up for however far the holder's moved since, and for our scaling
    struct MoreHUD
    {
        bool  placed  = false;  // never with its small card, which has no frame
        float x       = 0.0f;   // the frame, in the container
        float y       = 0.0f;
        float holderX = 0.0f;   // the holder as the frame was put there
        float holderY = 0.0f;
        float height  = 0.0f;
    };
    MoreHUD moreHUD;

    // read before the card's moved this frame, as the frame went by where the holder was
    void TrackMoreHUD(RE::GFxMovieView* view, float holderX, float holderY)
    {
        RE::GFxValue frame;
        float x;
        float y;
        if (!view->GetVariable(&frame, "_root.AHZItemCardContainer.AHZmoreHUDInventory_mc") || !frame.IsDisplayObject() || !GetNumber(frame, "_x", x) ||
            !GetNumber(frame, "_y", y)) {
            moreHUD = {};
            return;
        }
        if ((x != 0.0f || y != 0.0f) && (!moreHUD.placed || x != moreHUD.x || y != moreHUD.y)) {
            moreHUD = { true, x, y, holderX, holderY };
        }
        GetNumber(frame, "_height", moreHUD.height);
    }

    // the frame's bottom from the holder, as it would be at the menu's own size
    float MoreHUDBottom()
    {
        return moreHUD.y - moreHUD.holderY + moreHUD.height;
    }

    void HoldMoreHUD(RE::GFxMovieView* view)
    {
        RE::GFxValue container;
        if (!moreHUD.placed || card.baseScale <= 0.0f || !view->GetVariable(&container, "_root.AHZItemCardContainer") || !container.IsDisplayObject()) {
            return;
        }
        const float by  = card.scale / card.baseScale;
        const auto  set = [&](const char* member, float to) {
            if (float now; GetNumber(container, member, now) && std::abs(now - to) >= 0.06f) {
                container.SetMember(member, to);
            }
        };
        set("_xscale", 100.0f * by);
        set("_yscale", 100.0f * by);
        set("_x", card.x - moreHUD.holderX * by);
        set("_y", card.y - moreHUD.holderY * by);
    }

    // a bench's description, moved by its offset from where the menu put it, or with Auto-Adjustment centred over the card, which goes to
    // the layout's middle, and with it the item's requirements put in its place
    void PlaceMenuDescription(RE::GFxMovieView* view, bool settled)
    {
        RE::GFxValue clip;
        float x;
        float y;
        if (!IsCraftingMenu(view) || !view->GetVariable(&clip, "_root.Menu.MenuDescriptionHolder") || !clip.IsDisplayObject() || !GetNumber(clip, "_x", x) ||
            !GetNumber(clip, "_y", y)) {
            return;
        }

        // hidden till the menu's laid out, as it places it then (SkyUI 6 by the card, once its config loads), so it's only seen where it
        // goes, even left as it is
        if (!settled) {
            clip.SetMember("_visible", false);
            return;
        }
        if (std::isnan(labelBaseX)) {
            labelBaseX = x;
            labelBaseY = y;
        }

        float toX = labelBaseX;
        float toY = labelBaseY;
        if (Rect visible, bounds; IsAutoAdjust() && GetVisible(view, visible) && GetBounds(view, clip, bounds)) {
            const float middle = (visible.left + visible.right) * 0.5f + GetAutoLayout().cardX / stretch;
            toX = x + middle - (bounds.left + bounds.right) * 0.5f + (menuShown ? Settings::values.benchLabelX : 0.0f) / stretch;
            toY = labelBaseY - (menuShown ? Settings::values.benchLabelY : 0.0f);
        }
        if (std::abs(toX - x) > 0.5f) {
            clip.SetMember("_x", toX);
        }
        if (std::abs(toY - y) > 0.5f) {
            clip.SetMember("_y", toY);
        }

        // with Auto-Adjustment, once an item's highlighted, its requirements take the description's place, so the card can sit where it
        // does in the item menus at every bench, rather than each theme lifting it clear of the requirements under it to its own height
        RE::GFxValue              requirements;
        RE::GFxValue::DisplayInfo info;
        float                     atX;
        float                     atY;
        if (!view->GetVariable(&requirements, "_root.Menu.ItemInfoHolder.AdditionalDescriptionHolder") || !requirements.IsDisplayObject() ||
            !GetNumber(requirements, "_x", atX) || !GetNumber(requirements, "_y", atY)) {
            clip.SetMember("_visible", true);
            return;
        }
        requirements.GetDisplayInfo(&info);

        // some benches leave them on before an item's highlighted, faded out with the card, and others never fill them in
        RE::GFxValue itemCard;
        RE::GFxValue field;
        RE::GFxValue text;
        float        alpha = 100.0f;
        if (view->GetVariable(&itemCard, "_root.Menu.ItemInfoHolder.ItemInfo") && itemCard.IsDisplayObject()) {
            GetNumber(itemCard, "_alpha", alpha);
        }
        const bool filled = !(requirements.GetMember("AdditionalDescription", &field) && field.IsDisplayObject() && field.GetMember("text", &text) &&
                              text.IsString() && !*text.GetString());
        const bool shown  = filled && info.GetVisible() && alpha > 0.0f;

        // Flash stops a clip's own fades once a script moves it, so they're faded with the card from then on
        if (float now; requirementsFade && GetNumber(requirements, "_alpha", now) && std::abs(now - alpha) > 0.5f) {
            requirements.SetMember("_alpha", alpha);
        }

        // where the menu put them, unless they're still where they were moved to, which with Auto-Adjustment off they're put back from
        auto& moved = requirementsMoved;
        if (moved.valid && (atX != moved.x || atY != moved.y)) {
            moved = {};
        }
        if (!IsAutoAdjust()) {
            if (moved.valid) {
                requirements.SetMember("_x", moved.baseX);
                requirements.SetMember("_y", moved.baseY);
                moved = {};
            }
            requirementsShown = false;
            clip.SetMember("_visible", true);
            return;
        }
        // left empty, the description's back
        requirementsShown = filled && (requirementsShown || shown);
        clip.SetMember("_visible", !requirementsShown);
        if (!shown) {
            return;
        }

        // moved by however far its middle and top are from the description's on the menu, in its parent's units
        RE::GFxValue parent;
        Rect         spot;
        Rect         now;
        Rect         local;
        if (!GetBounds(view, clip, spot) || !GetBounds(view, requirements, now) || !requirements.GetMember("_parent", &parent) ||
            !GetBoundsIn(requirements, parent, local) || now.right <= now.left || now.bottom <= now.top) {
            return;
        }
        const float byX = (spot.left + spot.right - now.left - now.right) * 0.5f;
        const float byY = spot.top - now.top;
        if (std::abs(byX) > 0.5f || std::abs(byY) > 0.5f) {
            if (!moved.valid) {
                moved = { true, atX, atY };
            }
            requirementsFade = true;
            requirements.SetMember("_x", atX + byX * (local.right - local.left) / (now.right - now.left));
            requirements.SetMember("_y", atY + byY * (local.bottom - local.top) / (now.bottom - now.top));
            // as Flash keeps them, rounded to its twips, so the next frame finds them unchanged
            GetNumber(requirements, "_x", moved.x);
            GetNumber(requirements, "_y", moved.y);
        }
    }

    // settled means the menu has finished laying out, so the item menus' spot can be saved
    void UpdateCard(RE::GFxMovieView* view, bool settled)
    {
        // its size is read from its height, and any extra narrowing across (a stretched menu's) is kept as it is
        RE::GFxValue clip;
        float x;
        float y;
        float scale;
        float scaleX;
        if (!GetCard(view, clip) || !GetNumber(clip, "_x", x) || !GetNumber(clip, "_y", y) || !GetNumber(clip, "_yscale", scale) ||
            !GetNumber(clip, "_xscale", scaleX) || scale <= 0.0f) {
            return;
        }
        const float squash = scaleX / scale;
        TrackMoreHUD(view, x, y);

        // a bench's card is measured by the card itself, not its holder, which holds its requirements too, put above or below it
        RE::GFxValue shape = clip;
        if (IsCraftingMenu(view) && !(view->GetVariable(&shape, "_root.Menu.ItemInfoHolder.ItemInfo") && shape.IsDisplayObject())) {
            shape = clip;
        }

        // a bench's card is put on the item menus' spot, sized to match on screen. this is done again once the menu's laid out, because
        // a stretched menu may only know its stretch by then
        const auto putOnSpot = [&] {
            float left;
            float top;
            float right;
            if (card.onSpot || !IsCraftingMenu(view) || !GetBounds(view, shape, left, top, right)) {
                return;
            }
            GetCardSides(view, left, right);
            if (LoadSpots(); itemMenuCard.valid && IsAutoAdjust()) {
                const float by   = itemMenuCard.width / ((right - left) * stretch);
                const float spot = STAGE_MIDDLE + (itemMenuCard.centreX - itemMenuCard.width * 0.5f - STAGE_MIDDLE) / stretch;
                card.baseScale = scale * by;
                card.baseX     = spot - (left - x) * by;
                card.baseY     = itemMenuCard.top - (top - y) * by;
                card.onSpot    = true;
            }
        };

        // the card's shape (see Card), from its bounds now
        const auto measure = [&] {
            if (Rect local; GetParentShift(view, clip, card.parentShift, &local, &card.parentShiftY, &shape)) {
                card.hasCentre    = true;
                card.centreOffset = ((local.left + local.right) * 0.5f - x) / scale;
                card.topOffset    = (local.top - y) / scale;
                card.bottomOffset = (local.bottom - y) / scale;
                card.width        = (local.right - local.left) / scale;
            }
        };

        if (card.view != view || !card.placed) {
            card = { view, true, x, y, scale, x, y, scale };
            measure();
            putOnSpot();
        } else if (x != card.x || y != card.y || scale != card.scale) {
            // moved since by the menu or another mod, by however far it moved, as they move it by offsets (SkyUI's vertical one,
            // moreHUD's at a bench), so ours stay on top
            card.baseX     += x - card.x;
            card.baseY     += y - card.y;
            card.baseScale *= scale / card.scale;
            card.x          = x;
            card.y          = y;
            card.scale      = scale;
        }

        // now the menu's laid out, save the item menus' spot and measure the card's middle again
        if (settled && !card.spotTaken) {
            card.spotTaken = true;
            measure();
            card.onSpot = false;
            putOnSpot();
            // the spot is where the menu put the card, before it was moved
            if (Rect now; !IsCraftingMenu(view) && GetBounds(view, clip, now)) {
                GetCardSides(view, now.left, now.right);
                const float dx = card.baseX - x;
                itemMenuCard = { true, (now.left + now.right) * 0.5f + dx, now.top + card.baseY - y, now.right - now.left };
                SaveSpots();
            }
        }

        // without Auto-Adjustment, where the menu puts it. with it, the layout places it across, and the sliders nudge it from there,
        // positive right and up
        const auto& values = Settings::values;
        float toScale = card.baseScale;
        float toX     = card.baseX;
        float toY     = card.baseY;
        if (IsAutoAdjust()) {
            toScale = card.baseScale * (menuShown ? CardScale() : 1.0f);

            // brought down to just above the bar along the bottom, where a theme (vanilla's) sits it well above, leaving more of the player
            // in view, the item menus' bar or a bench's. never up, where one sits it lower already
            for (const char* path : { "_root.Menu_mc.bottomBar", "_root.Menu.BottomBarInfo" }) {
                RE::GFxValue bar;
                Rect         under;
                if (card.hasCentre && view->GetVariable(&bar, path) && bar.IsDisplayObject() && GetBounds(view, bar, under)) {
                    const float bottom = card.parentShiftY + toY + card.bottomOffset * toScale;
                    if (moreHUD.placed && card.baseScale > 0.0f) {
                        // by its frame, up or down, so it's clear of the bar and in the same place in every menu
                        toY = under.top - AUTO_FRAME_BAR_GAP - card.parentShiftY - MoreHUDBottom() * toScale / card.baseScale;
                    } else {
                        toY += std::max(under.top - AUTO_CARD_BAR_GAP - bottom, 0.0f);
                    }
                    break;
                }
            }
            if (Rect visible; card.hasCentre && GetVisible(view, visible)) {
                const float middle = (visible.left + visible.right) * 0.5f + GetAutoLayout().cardX / stretch;
                toX = middle - card.parentShift - card.centreOffset * toScale;
            }
            if (menuShown) {
                toX += values.itemCardX / stretch;
                toY -= values.itemCardY;
            }
        }

        if (std::abs(toX - x) < 0.06f && std::abs(toY - y) < 0.06f && std::abs(toScale - scale) < 0.01f) {
            HoldMoreHUD(view);
            return;
        }

        clip.SetMember("_x", toX);
        clip.SetMember("_y", toY);
        clip.SetMember("_xscale", toScale * squash);
        clip.SetMember("_yscale", toScale);

        // as Flash keeps them, rounded to its twips, so the next frame finds them unchanged
        GetNumber(clip, "_x", card.x);
        GetNumber(clip, "_y", card.y);
        GetNumber(clip, "_yscale", card.scale);
        HoldMoreHUD(view);
    }

    // stock SkyUI's preview: its height and scale settings, how far down the screen its middle sits with them, and an area to fit it
    constexpr float STOCK_PREVIEW_Z     = 10.625f;
    constexpr float STOCK_PREVIEW_SCALE = 1.5f;
    constexpr float STOCK_PREVIEW_DOWN  = 275.0f;
    constexpr float STOCK_AREA_SIZE     = 250.0f;

    // SkyUI's area for turning and zooming the preview with the mouse, kept over the preview, as SkyUI's follows the card
    void UpdateRotationArea(RE::GFxMovieView* view)
    {
        RE::GFxValue clip;
        const bool itemMenu = view->GetVariable(&clip, "_root.Menu_mc.mouseRotationRect") && clip.IsDisplayObject();
        if (!itemMenu && !(view->GetVariable(&clip, "_root.Menu.MouseRotationRect") && clip.IsDisplayObject())) {
            return;
        }

        auto* manager = RE::Inventory3DManager::GetSingleton();
        Rect  visible;
        float shiftX;
        float shiftY;
        if (!manager || manager->itemScale <= 0.0f || !GetVisible(view, visible) || !GetParentShift(view, clip, shiftX, nullptr, &shiftY)) {
            return;
        }

        // on top, as it only takes the mouse with nothing over it, and some layouts put the card there
        if (itemMenu && !areaRaised) {
            areaRaised = true;
            RE::GFxValue parent;
            RE::GFxValue depth;
            if (clip.GetMember("_parent", &parent) && parent.Invoke("getNextHighestDepth", &depth, nullptr, 0) && depth.IsNumber()) {
                clip.Invoke("swapDepths", nullptr, &depth, 1);
            }
        }

        // a preview unit is as many pixels up as across. a cropped menu's pixels are larger, a stretched one's narrower
        const float unit    = PREVIEW_SHARE_PER_UNIT * (visible.right - visible.left);
        const float tall    = (visible.bottom - visible.top) / 720.0f;
        const float half    = STOCK_AREA_SIZE * tall * manager->itemScale / STOCK_PREVIEW_SCALE * 0.5f;
        const float middleX = (visible.left + visible.right) * 0.5f - manager->itemPos.x * unit;
        const float middleY = visible.top + STOCK_PREVIEW_DOWN * tall - (manager->itemPos.z - STOCK_PREVIEW_Z) * unit * stretch;

        // zoomed in, the preview fills the screen and the menu fades, so the area does too, as SkyUI only zooms out over it
        const float zoom = std::clamp(manager->GetRuntimeData().zoomProgress, 0.0f, 1.0f);
        const Rect  area{ Lerp(middleX - half / stretch, visible.left, zoom) - shiftX, Lerp(middleY - half, visible.top, zoom) - shiftY,
                          Lerp(middleX + half / stretch, visible.right, zoom) - shiftX, Lerp(middleY + half, visible.bottom, zoom) - shiftY };

        const auto set = [&](const char* member, float value) {
            if (float now; GetNumber(clip, member, now) && std::abs(now - value) >= 0.5f) {
                clip.SetMember(member, value);
            }
        };
        set("_x", area.left);
        set("_y", area.top);
        set("_width", area.right - area.left);
        set("_height", area.bottom - area.top);
    }

    // the models already loaded keep where they were placed as they loaded, so they're moved by however far the preview's position and
    // scale just moved. later ones load where it now is
    void MoveLoadedModels(RE::Inventory3DManager* manager, const RE::NiPoint3& by, float scaleBy)
    {
        for (auto& model : manager->GetRuntimeData().loadedModels) {
            if (auto* node = model.spModel.get()) {
                node->local.translate += by;
                node->local.scale *= scaleBy;
                RE::NiUpdateData data{};
                node->Update(data);
            }
        }
    }

    void UpdatePreview()
    {
        // with Auto-Adjustment, the layout's place, nudged by the sliders, positive right and up (a lower x is further right). without
        // it, where the menu puts it
        const auto& values  = Settings::values;
        const float offsetX = menuShown ? -values.itemPreviewX / PIXELS_PER_UNIT : 0.0f;
        const float offsetZ = menuShown ? values.itemPreviewY / PIXELS_PER_UNIT : 0.0f;
        const bool  forced  = IsAutoAdjust();
        const auto  layout  = GetAutoLayout();
        const float drop    = RE::UI::GetSingleton()->IsMenuOpen(RE::MagicMenu::MENU_NAME) ? AUTO_MAGIC_DROP : 0.0f;
        const auto  to = [&](Axis axis) {
            return [&, axis](float base) {
                if (forced) {
                    return axis == kX ? AutoPreviewX(layout) + offsetX : axis == kZ ? layout.previewZ - drop + offsetZ : layout.previewScale * (menuShown ? PreviewScale() : 1.0f);
                }
                return base;
            };
        };

        auto* ini = RE::INISettingCollection::GetSingleton();
        for (auto& one : previewSettings) {
            if (auto* setting = ini ? ini->GetSetting(one.name) : nullptr) {
                Apply(setting->data.f, one.value, to(one.axis));
            }
        }

        auto* manager = RE::Inventory3DManager::GetSingleton();
        if (!manager) {
            return;
        }

        // the preview manager reads the settings as a menu opens, so what it holds may already be one of them as set here, the offsets
        // already on. its base is then that setting's
        const auto knownBase = [&](Axis axis, float current, Value& value) {
            if (value.valid && current == value.last) {
                return;
            }
            for (const auto& one : previewSettings) {
                if (one.axis == axis && one.value.valid && current == one.value.last) {
                    value = { true, one.value.base, current };
                    return;
                }
            }
        };
        knownBase(kX,     manager->itemPos.x,     managerValues[0]);
        knownBase(kZ,     manager->itemPos.z,     managerValues[1]);
        knownBase(kScale, manager->itemScale,     managerValues[2]);
        knownBase(kX,     manager->itemPosCopy.x, managerValues[3]);
        knownBase(kZ,     manager->itemPosCopy.z, managerValues[4]);
        knownBase(kScale, manager->itemScaleCopy, managerValues[5]);

        // every menu's preview goes where the inventory's is, depth included, so the sliders place it the same everywhere: benches, the
        // container and magic menus place theirs a little differently
        const RE::NiPoint3 from = manager->itemPos;
        const float scale = manager->itemScale;
        bool changed = false;
        if (IsAutoAdjust()) {
            const auto onInventory = [&](Value& value, float current, const PreviewSetting& setting) {
                if (!value.valid || current != value.last) {
                    value = { true, setting.value.base, current };
                } else {
                    value.base = setting.value.base;
                }
            };
            if (previewSettings[1].value.valid && previewSettings[5].value.valid && previewSettings[9].value.valid) {
                onInventory(managerValues[0], manager->itemPos.x,     previewSettings[1]);
                onInventory(managerValues[1], manager->itemPos.z,     previewSettings[5]);
                onInventory(managerValues[2], manager->itemScale,     previewSettings[9]);
                onInventory(managerValues[3], manager->itemPosCopy.x, previewSettings[1]);
                onInventory(managerValues[4], manager->itemPosCopy.z, previewSettings[5]);
                onInventory(managerValues[5], manager->itemScaleCopy, previewSettings[9]);
            }
            auto*       depth   = ini ? ini->GetSetting("fInventory3DItemPosYWide:Interface") : nullptr;
            const float toDepth = forced ? AUTO_DEPTH : depth ? depth->data.f : manager->itemPos.y;
            if (manager->itemPos.y != toDepth) {
                manager->itemPos.y     = toDepth;
                manager->itemPosCopy.y = toDepth;
                changed = true;
            }
        }

        changed |= Apply(manager->itemPos.x, managerValues[0], to(kX));
        changed |= Apply(manager->itemPos.z, managerValues[1], to(kZ));
        changed |= Apply(manager->itemScale, managerValues[2], to(kScale));

        Apply(manager->itemPosCopy.x, managerValues[3], to(kX));
        Apply(manager->itemPosCopy.z, managerValues[4], to(kZ));
        Apply(manager->itemScaleCopy, managerValues[5], to(kScale));

        if (changed && scale > 0.0f) {
            MoveLoadedModels(manager, manager->itemPos - from, manager->itemScale / scale);
        }
    }
}

namespace
{
    // set when an item menu opens, so the next update starts fresh
    std::atomic_bool menuOpened = true;
}

namespace ItemDisplay
{
    void OnMenuOpen(std::string_view menuName)
    {
        if (menuName == RE::InventoryMenu::MENU_NAME || menuName == RE::MagicMenu::MENU_NAME ||
            menuName == RE::BarterMenu::MENU_NAME || menuName == RE::ContainerMenu::MENU_NAME ||
            menuName == RE::GiftMenu::MENU_NAME || Settings::IsCraftingMenu(menuName)) {
            menuOpened = true;
        }

        // a book's model is taken afresh as it opens. not after, as one open or closing already has our move in it, so taking it then
        // would move it again (an item menu opening again as a book read from it closes)
        if (menuName == RE::BookMenu::MENU_NAME) {
            openBook        = {};
            openedBookPctX  = bookWidthSetting.valid ? bookWidthSetting.last : openedBookPctX;
            openedBookPctY  = bookHeightSetting.valid ? bookHeightSetting.last : openedBookPctY;
            openedBookScale = bookSetScale;
        }
    }

    bool& AutoAdjustSetting()
    {
        return itemLayout == Layout::kStock ? Settings::values.autoAdjust : Settings::values.autoAdjustOwn;
    }

    bool IsAutoAdjusted()
    {
        return IsAutoAdjust();
    }

    void UpdateBook()
    {
        auto* ini     = RE::INISettingCollection::GetSingleton();
        auto* width   = ini ? ini->GetSetting("fBookPosWidthPercentage:Interface") : nullptr;
        auto* height  = ini ? ini->GetSetting("fBookPosHeightPercentage:Interface") : nullptr;
        auto* bookOut = ini ? ini->GetSetting("fBookDistance:Interface") : nullptr;
        auto* noteOut = ini ? ini->GetSetting("fNoteDistance:Interface") : nullptr;
        if (!width || !height || !bookOut || !noteOut) {
            return;
        }

        float      size   = 1.0f;
        const auto target = [&size](bool across) {
            return [&size, across](float base) {
                float x;
                float y;
                GetBookTargets(x, y, size, across ? base : 0.5f, across ? 0.5f : base);
                return across ? x : y;
            };
        };
        Apply(width->data.f, bookWidthSetting, target(true));
        Apply(height->data.f, bookHeightSetting, target(false));

        const auto closer = [&size](float base) { return base / size; };
        Apply(bookOut->data.f, bookDistanceSetting, closer);
        Apply(noteOut->data.f, noteDistanceSetting, closer);
        bookSetScale = size;
    }

    void UpdateBookModel(RE::BookMenu* bookMenu)
    {
        if (!bookMenu) {
            return;
        }
        const auto& rt   = bookMenu->GetRuntimeData();
        auto*       node = rt.bookModel.get();
        if (!node) {
            openBook = {};
            return;
        }

        // the game animates it closed from wherever it is, so leave it alone
        if (rt.closeMenu || !bookWidthSetting.valid || !bookHeightSetting.valid) {
            return;
        }

        if (openBook.node != node) {
            openBook = { node, node->local.translate, node->local.translate, node->local.scale, node->local.scale };
        } else {
            if (node->local.translate != openBook.lastSetPos) {
                openBook.basePos = node->local.translate;
            }
            if (node->local.scale != openBook.lastSetScale) {
                openBook.baseScale = node->local.scale;
            }
        }

        float pctX;
        float pctY;
        float scale;
        GetBookTargets(pctX, pctY, scale, bookWidthSetting.base, bookHeightSetting.base);

        // only for sliders changed while it's open. x is flipped, as BookMenu's camera faces the other way, and the view's size was
        // measured in game at 21:9
        constexpr float BOOK_HEIGHT_PER_DEPTH = 0.1792f;
        constexpr float BOOK_WIDTH_PER_DEPTH  = 0.2848f;
        const float        depth = std::abs(openBook.basePos.y);
        const RE::NiPoint3 delta{
            -(pctX - openedBookPctX) * BOOK_WIDTH_PER_DEPTH * depth,
            0.0f,
            -(pctY - openedBookPctY) * BOOK_HEIGHT_PER_DEPTH * depth
        };

        const RE::NiPoint3 desiredPos   = openBook.basePos + delta;
        const float        desiredScale = openBook.baseScale * scale / openedBookScale;

        if (node->local.translate != desiredPos || node->local.scale != desiredScale) {
            node->local.translate = desiredPos;
            node->local.scale     = desiredScale;
            RE::NiUpdateData data{};
            node->Update(data);
        }

        openBook.lastSetPos   = desiredPos;
        openBook.lastSetScale = desiredScale;
    }

    void Update(RE::GFxMovieView* view)
    {
        if (!Settings::values.enabled || !view) {
            return;
        }

        // a vanilla menu lays itself out over its first frames, and SkyUI's once its config loads. each menu that opens starts fresh
        constexpr int SETTLE_FRAMES = 10;
        static RE::GFxMovieView* settling = nullptr;
        static int frames = 0;
        static bool ready = false;
        if (view != settling || menuOpened.exchange(false)) {
            settling          = view;
            frames            = 0;
            ready             = false;
            card              = {};
            moreHUD           = {};
            labelBaseX        = NAN;
            labelBaseY        = NAN;
            requirementsShown = false;
            requirementsMoved = {};
            requirementsFade  = false;
            areaRaised        = false;
            menuLayout        = Layout::kUnknown;
            shownMenu         = MenuOf(view);
        }
        menuShown = shownMenu.empty() || Settings::IsWatchedMenu(shownMenu);

        // read the menu's stretch first, as everything below is placed by it
        if (Rect visible; !GetVisible(view, visible)) {
            stretch = 1.0f;
        }

        // SkyUI's menus once SkyUI has laid them out
        if (menuLayout == Layout::kUnknown) {
            if (IsCraftingMenu(view)) {
                menuLayout = itemLayout;
            } else if (!IsSkyUI(view)) {
                menuLayout = IsCropped(view) ? Layout::kOwn : Layout::kStock;
            } else if (!IsSkyUIWaiting(view)) {
                menuLayout = itemLayout = CheckLayout(view);
            }
        }

        // the preview, book position and rotation area from the first frame, as they go by the game's settings
        UpdatePreview();
        UpdateBook();
        UpdateRotationArea(view);

        // with Auto-Adjustment, the card is too, as its position across doesn't depend on the menu's layout
        constexpr int GIVE_UP_FRAMES = 600;
        if (!ready) {
            const bool waiting = IsSkyUI(view) ? IsSkyUIWaiting(view) : frames < SETTLE_FRAMES;
            if (waiting && frames < GIVE_UP_FRAMES) {
                ++frames;
                PlaceMenuDescription(view, false);
                if (IsAutoAdjust()) {
                    UpdateCard(view, false);
                }
                return;
            }
            ready = true;
        }

        UpdateCard(view, true);
        PlaceMenuDescription(view, true);
    }

}