#include "MenuCamera.h"

#include "EventProcessor.h"
#include "ItemDisplay.h"
#include "MenuPose.h"
#include "SettingsUI.h"
#include "SpellHand.h"

// windows.h macro
#undef GetObject

namespace
{
    // the body framed from the top of the screen nearly to the bottom, as -1 to 1 from the bottom up
    constexpr float FRAMING_TOP    = 1.0f;
    constexpr float FRAMING_BOTTOM = -0.9f;

    // where the item list ends when it can't be read (at a bench), as a share of a 16:9 screen's width
    constexpr float DEFAULT_LIST_EDGE = 0.45f;

    // how far across from the list the player's framed at 16:9 (0 at its edge, 1 at the screen's), and at a workbench with its own
    // camera, nearer, leaving room for the crafting bench
    constexpr float FRAMING_ACROSS = 0.5f;
    constexpr float BENCH_ACROSS   = 0.1f;
    constexpr float NORMAL_ASPECT  = 16.0f / 9.0f;

    // where skyui's list panel comes to rest in its menus once it has slid in (InventoryLists.swf: from -100 to 25 as the menu opens)
    constexpr float PANEL_REST_X = 25.0f;

    // someone held by the one shown (carried, or riding behind them) has their 3D closer to them, or to their horse, than two people can
    // stand. measured across the ground, as someone carried sits up at the carrier's arm or shoulder, and only so far up or down, so
    // someone on the floor above or below isn't counted. a 3D further than HELD_REACH from its own actor is posed there by another mod
    constexpr float HELD_REACH  = 50.0f;
    constexpr float HELD_HEIGHT = 250.0f;

    // an animal posed in your arms by another mod (Cat Carry) sits further out in front of you, so it's looked for this far away
    constexpr float POSED_REACH = 120.0f;

    // the room round the body when they're holding someone, so whoever's riding behind or carried fits in too (FUCK's own is 1.15)
    constexpr float HOLDING_MARGIN    = 1.4f;
    constexpr float CLOSE_WORK_MARGIN = 1.4f;  // room round the upper body at a desk's alchemy lab or enchanter

    // if the player is going faster than this as the menu opens, they count as moving and the view stays behind them. walking is around 80
    constexpr float MOVING_SPEED = 50.0f;
    constexpr float TURN_AFTER   = 0.5f;   // seconds stopped before someone who was moving is turned to face the camera

    // FUCK-RACE's prompt lock, plus quantity and book menus
    bool IsPromptOpen()
    {
        auto* ui = RE::UI::GetSingleton();
        return ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME)                      ||
               ui->IsMenuOpen(RE::InterfaceStrings::GetSingleton()->quantityMenu) ||
               ui->IsMenuOpen(RE::BookMenu::MENU_NAME)                            ;
    }

    template <class T>
    bool IsCursorOverList(RE::UI* ui)
    {
        const auto menu = ui->GetMenu<T>();
        if (!menu || !menu->uiMovie || !menu->GetRuntimeData().itemList) {
            return false;
        }

        // menu alpha 0 means the list is hidden, so it never blocks the turn
        RE::GFxValue alpha;
        if (menu->uiMovie->GetVariable(&alpha, "_root._alpha") && alpha.IsNumber() && alpha.GetNumber() == 0.0) {
            return false;
        }

        RE::GFxValue x;
        RE::GFxValue y;
        menu->uiMovie->GetVariable(&x, "_root._xmouse");
        menu->uiMovie->GetVariable(&y, "_root._ymouse");

        const RE::GFxValue args[3]{ x, y, RE::GFxValue(false) };
        RE::GFxValue hit;
        return menu->GetRuntimeData().itemList->root.Invoke("hitTest", &hit, args, 3) && hit.GetBool();
    }

    // the item list's right edge where it comes to rest, as a share of the screen's width. skyui slides the list's panel in as the menu opens,
    // so the edge is moved by however far the panel still has to go
    template <class T>
    std::optional<float> GetMenuListEdge(RE::UI* ui)
    {
        const auto menu = ui->GetMenu<T>();
        if (!menu || !menu->uiMovie || !menu->GetRuntimeData().itemList) {
            return std::nullopt;
        }

        auto& list = menu->GetRuntimeData().itemList->root;

        RE::GFxValue root;
        RE::GFxValue bounds;
        RE::GFxValue xMax;
        if (!menu->uiMovie->GetVariable(&root, "_root")) {
            return std::nullopt;
        }

        list.Invoke("getBounds", &bounds, &root, 1);
        if (!bounds.IsObject() || !bounds.GetMember("xMax", &xMax) || !xMax.IsNumber()) {
            return std::nullopt;
        }

        float stageEdge = static_cast<float>(xMax.GetNumber());

        RE::GFxValue panel;
        RE::GFxValue panelName;
        RE::GFxValue panelX;
        if (list.GetMember("_parent", &panel) && panel.IsDisplayObject() && panel.GetMember("_name", &panelName) && panelName.IsString() &&
            std::string_view(panelName.GetString()) == "panelContainer" && panel.GetMember("_x", &panelX) && panelX.IsNumber()) {
            stageEdge += PANEL_REST_X - static_cast<float>(panelX.GetNumber());
        }

        // as long as it's somewhere sensible, as a theme may lay it out differently
        const float width = FUCK::GetDisplaySize().x;
        const float edge = FUCK::TranslateScaleformToScreen(stageEdge, 0.0f).x;
        if (width <= 0.0f || edge < width * 0.15f || edge > width * 0.6f) {
            return std::nullopt;
        }

        return edge / width;
    }

    // a book's open, over an item menu or read in the world, and how far the framing's eased over for it, 0 to 1
    bool  readingBook = false;
    float bookPan     = 0.0f;

    // where the item list ends and the player's space begins. there's no list when reading in the world, so we use the last one we saw,
    // or a close guess, to keep the framing the same as reading from a menu
    float GetListEdge()
    {
        static std::optional<float> lastEdge;

        auto*      ui   = RE::UI::GetSingleton();
        const auto edge = GetMenuListEdge<RE::InventoryMenu>(ui)
            .or_else([&] { return GetMenuListEdge<RE::MagicMenu>(ui); })
            .or_else([&] { return GetMenuListEdge<RE::BarterMenu>(ui); })
            .or_else([&] { return GetMenuListEdge<RE::ContainerMenu>(ui); })
            .or_else([&] { return GetMenuListEdge<RE::GiftMenu>(ui); });
        if (edge) {
            lastEdge = edge;
            return *edge;
        }

        const ImVec2 display = FUCK::GetDisplaySize();
        const float  aspect  = display.y > 0.0f ? display.x / display.y : NORMAL_ASPECT;
        const float  share   = NORMAL_ASPECT / std::max(aspect, NORMAL_ASPECT);
        return readingBook ? lastEdge.value_or(0.5f + (DEFAULT_LIST_EDGE - 0.5f) * share) : DEFAULT_LIST_EDGE * share;
    }

    // the automatic frame shift on wider screens: a base amount for 21:9 (43:18), extra outside crafting menus, and more for 32:9
    constexpr float WIDE_FRAME_SHIFT       = -0.35f;
    constexpr float WIDE_FRAME_SHIFT_ITEMS = -0.2f;
    constexpr float WIDE_FRAME_SHIFT_SUPER = -0.4f;
    constexpr float WIDE_ASPECT            = 43.0f / 18.0f;
    constexpr float SUPER_WIDE_ASPECT      = 32.0f / 9.0f;
    constexpr float BOOK_FRAME_SHIFT       =  0.28f;  // reading, right of where they are at 16:9
    constexpr float WIDE_BOOK_FRAME_SHIFT  =  0.2f;   // and from 21:9 up, eased between
    constexpr float BOOK_EDGE_ROOM         =  0.5f;   // and no nearer the screen's right edge than this, in half its height

    // the Tilt Offset, in radians
    float GetTilt()
    {
        return Settings::values.tilt * RE::NI_PI / 180.0f;
    }

    // the magic menu's spell preview, framed further right
    bool spellFramed = false;
    bool spellReadied = false;  // and with hands readied, framed as they stand, a touch further out on a narrow screen

    // Remember Camera: this session's camera is kept for the next. the spell preview's view is its own, so the view it took over from is
    // kept aside as it does (ApplySpellView), to ease back to as it ends, and put back before the session ends in it, so that's the one
    // remembered rather than the spell's. its facing only with Remember Facing
    bool                            remembering       = false;
    bool                            rememberingFacing = false;
    std::optional<FUCK::CameraView> keptView;

    // 16:9 and narrower, where the spell held up has little room beside the list, so it's framed looser, and with Auto-Adjustment the
    // menu's own 3D spell, over the player, is hidden. a theme Auto-Adjustment's off for may have moved it out of the way already
    constexpr float NARROW_ASPECT = 2.0f;  // between 16:9 and 21:9
    bool            spellPreviewHidden = false;

    bool IsNarrow()
    {
        const ImVec2 display = FUCK::GetDisplaySize();
        return display.y > 0.0f && display.x / display.y < NARROW_ASPECT;
    }

    // by the settings, with the menus closed too, as the magic menu loads the spell hovered as it's made, before it's open to hide it
    // then. hidden in the magic menu alone, so whatever's open meanwhile. not under Fitting Room's outfit editor, where the spell isn't
    // held up, nor in a magic menu nobody's shown in (in combat, seated), where it's back with the next spell hovered. nor for a power, a
    // shout, or an active effect, which no hand holds
    bool HidesSpellPreview()
    {
        const auto& values = Settings::values;
        auto*       ui     = RE::UI::GetSingleton();
        const bool  open   = ui && ui->IsMenuOpen(RE::MagicMenu::MENU_NAME);
        const bool  shown  = !open || (MenuCamera::GetSingleton()->IsActive() && SpellHand::HoversHandSpell());
        return values.enabled && values.previewSpell && values.showMagic && values.hideSpell3D && shown && IsNarrow() &&
               ItemDisplay::AutoAdjustSetting() && !EventProcessor::GetSingleton()->IsFittingRoomOpen();
    }

    // a weapon or spell out, drawing or putting away. equipping in a menu can put it away and draw it again, so a change only counts
    // once it's held for a moment (MenuCamera::Update)
    bool IsReadiedNow()
    {
        return RE::PlayerCharacter::GetSingleton()->AsActorState()->GetWeaponState() != RE::WEAPON_STATE::kSheathed;
    }

    // at a smelter, whose view on a wide screen sits the player further right and turns back the other way a little
    bool atSmelter = false;

    // how far the screen is from 16:9 to 21:9, 0 to 1. what's set for 16:9 holds there, and wider screens ease over to their own
    float WideShare()
    {
        const ImVec2 display = FUCK::GetDisplaySize();
        const float  aspect  = display.y > 0.0f ? display.x / display.y : NORMAL_ASPECT;
        return std::clamp((aspect - NORMAL_ASPECT) / (WIDE_ASPECT - NORMAL_ASPECT), 0.0f, 1.0f);
    }

    // how far right or left the player is moved from the default framing
    float GetFrameShift()
    {
        constexpr float SMELTER_FRAME_SHIFT = 0.3f;
        const ImVec2 display = FUCK::GetDisplaySize();
        const float  aspect  = display.y > 0.0f ? display.x / display.y : NORMAL_ASPECT;
        const float  wide    = WideShare();
        const float  ultra   = std::clamp((aspect - WIDE_ASPECT) / (SUPER_WIDE_ASPECT - WIDE_ASPECT), 0.0f, 1.0f);
        auto*        ui      = RE::UI::GetSingleton();
        const bool   bench   = ui->IsMenuOpen(RE::CraftingMenu::MENU_NAME) || ui->IsMenuOpen(Settings::STAFF_CRAFTING_MENU.data());
        return Settings::values.frameShift +
               (WIDE_FRAME_SHIFT + (bench ? 0.0f : WIDE_FRAME_SHIFT_ITEMS) + (bench && atSmelter ? SMELTER_FRAME_SHIFT : 0.0f)) * wide +
               WIDE_FRAME_SHIFT_SUPER * ultra;
    }

    // how much bigger the FOV setting shows the body than at its default. half of what a camera standing still would give: the framing
    // moves the camera back as the FOV narrows, and in as it widens, so the lens changes less than a plain zoom would, while the
    // slider still zooms the way it reads
    float FovZoom()
    {
        constexpr float SHARE   = 0.5f;
        constexpr float RADIANS = RE::NI_PI / 180.0f;
        const float fov  = std::clamp(Settings::values.startFov, 1.0f, 170.0f);
        const float base = Settings::Values{}.startFov;
        return std::pow(std::tan(base * 0.5f * RADIANS) / std::tan(fov * 0.5f * RADIANS), SHARE);
    }

    // the body framed between the item list's edge and the screen's right edge (FRAMING_ACROSS, or BENCH_ACROSS at a bench), where it
    // is at 16:9, the same distance from the screen's middle on a wider screen plus the frame shift, so the player can sit more
    // in the wider space rather than by the list
    FUCK::CameraScreenRect GetFraming(float listEdge, bool bench = false)
    {
        constexpr float MIDDLE_Y = (FRAMING_TOP + FRAMING_BOTTOM) * 0.5f;
        constexpr float HALF_HEIGHT = (FRAMING_TOP - FRAMING_BOTTOM) * 0.5f;

        const ImVec2 display = FUCK::GetDisplaySize();
        const float aspect = display.y > 0.0f ? display.x / display.y : NORMAL_ASPECT;

        // in half the screen's height from its middle, where the list keeps its width as the screen widens
        const float across = bench ? BENCH_ACROSS : FRAMING_ACROSS;
        const float list = listEdge * 2.0f * aspect;
        const float base = list - NORMAL_ASPECT + across * (2.0f * NORMAL_ASPECT - list);
        float       x    = base + GetFrameShift();

        // reading, where they are at 16:9 and a little further right, making room for the open book left of them. only ever further right,
        // and not off the screen's edge, with a Horizontal Offset of the user's that puts them near it already
        if (bookPan > 0.0f) {
            const float reading = bookPan * bookPan * (3.0f - 2.0f * bookPan);
            const float shift   = BOOK_FRAME_SHIFT + (WIDE_BOOK_FRAME_SHIFT - BOOK_FRAME_SHIFT) * WideShare();
            const float book    = std::max(x, std::min(base + Settings::values.frameShift + shift, aspect - BOOK_EDGE_ROOM));
            x += (book - x) * reading;
        }

        // the spell preview, further right, with the hand held up on the list's side. narrow, less far over, smaller and a little higher,
        // as the camera pans down and out, so a raised hand or a head turned away isn't cut off. FUCK eases over as it changes
        constexpr float SPELL_FRAME_SHIFT        = 0.15f;
        constexpr float SPELL_NARROW_FRAME_SHIFT = 0.25f;
        constexpr float SPELL_NARROW_RISE        = 0.18f;  // in half the screen's height
        constexpr float SPELL_NARROW_SCALE       = 0.75f;
        constexpr float SPELL_READIED_SCALE      = 0.92f;
        float           y                        = MIDDLE_Y + Settings::values.frameShiftY;
        float           half                     = HALF_HEIGHT * FovZoom();
        if (spellFramed && IsNarrow()) {
            x += SPELL_NARROW_FRAME_SHIFT;
            y += SPELL_NARROW_RISE;
            half *= SPELL_NARROW_SCALE;
        } else if (spellFramed) {
            x += SPELL_FRAME_SHIFT;
        } else if (spellReadied && IsNarrow()) {
            half *= SPELL_READIED_SCALE;
        }
        return { x / aspect, y, half };
    }

    bool IsCursorOverList()
    {
        auto* ui = RE::UI::GetSingleton();
        return IsCursorOverList<RE::InventoryMenu>(ui) ||
               IsCursorOverList<RE::MagicMenu>(ui)     ||
               IsCursorOverList<RE::BarterMenu>(ui)    ||
               IsCursorOverList<RE::ContainerMenu>(ui) ||
               IsCursorOverList<RE::GiftMenu>(ui)      ;
    }

    // the face as the menu caught it. expression mods run on papyrus, which stops in a paused menu, so a face caught mid-blink or mid-expression
    // would hold for the whole menu. it eases to neutral with the eyes open instead, and goes back as it was after. thank you to Menu Studio again
    struct SavedFace
    {
        std::vector<float> expression;
        std::vector<float> modifier;
        std::vector<float> phoneme;
        bool exprOverride = false;
        bool saved = false;
    };
    SavedFace savedFace;

    void CopyOut(const RE::BSFaceGenKeyframeMultiple& keyframe, std::vector<float>& out)
    {
        if (keyframe.values && keyframe.count > 0) {
            out.assign(keyframe.values, keyframe.values + keyframe.count);
        } else {
            out.clear();
        }
    }

    void CopyIn(RE::BSFaceGenKeyframeMultiple& keyframe, const std::vector<float>& in)
    {
        if (keyframe.values && keyframe.count == in.size() && !in.empty()) {
            std::copy(in.begin(), in.end(), keyframe.values);
            keyframe.isUpdated = true;
        }
    }

    void OpenEyes(RE::BSFaceGenAnimationData* face)
    {
        using Modifier = RE::BSFaceGenKeyframeMultiple::Modifier;
        if (auto& modifier = face->modifierKeyFrame; modifier.values && modifier.count > Modifier::BlinkRight) {
            modifier.values[Modifier::BlinkLeft] = 0.0f;
            modifier.values[Modifier::BlinkRight] = 0.0f;
        }
        // a blink caught closing or opening rewrites the lids shut on the next face update, so it goes back to waiting. unk21A is the
        // engine's own eyes-shut hold, left alone
        if (!face->unk21A) {
            face->eyesBlinkingStage = RE::BSFaceGenAnimationData::EyesBlinkingStage::BlinkDelay;
            if (auto& lids = face->modifier3; lids.values && lids.count > Modifier::BlinkRight) {
                lids.values[Modifier::BlinkLeft] = 0.0f;
                lids.values[Modifier::BlinkRight] = 0.0f;
                lids.isUpdated = false;
            }
        }
    }

    void NeutralFace(RE::Actor* actor)
    {
        auto* face = actor->GetFaceGenAnimationData();
        if (!face) {
            return;
        }

        CopyOut(face->expressionKeyFrame, savedFace.expression);
        CopyOut(face->modifierKeyFrame, savedFace.modifier);
        CopyOut(face->phenomeKeyFrame, savedFace.phoneme);
        savedFace.exprOverride = face->exprOverride;
        savedFace.saved = true;

        // an expression mod's override would stop the reset, so it's lifted for the menu and handed back after
        face->ClearExpressionOverride();
        face->Reset(0.25f, true, true, false, false);

        // the eyelids open at once rather than easing, and the next blink waits a moment
        OpenEyes(face);
        face->eyesBlinkingTimer = 3.0f;
    }

    void Clear(RE::BSFaceGenKeyframeMultiple& keyframe)
    {
        if (keyframe.values && keyframe.count > 0) {
            std::fill_n(keyframe.values, keyframe.count, 0.0f);
            keyframe.isUpdated = true;
        }
    }

    // someone else's face straight to neutral in a paused menu, dropping a line they're partway through, as one more frame of the game's
    // face update runs as the menu opens and none after it. not put back after, as the line would stick. with skyrim souls they finish it
    void SettleFace(RE::Actor* actor)
    {
        auto* face = actor->GetFaceGenAnimationData();
        if (!face) {
            return;
        }

        face->ClearExpressionOverride();
        face->Reset(0.0f, true, true, false, false);
        RE::BSSpinLockGuard guard{ face->lock };
        for (auto* keyframe : { &face->expressionKeyFrame, &face->modifierKeyFrame, &face->phenomeKeyFrame, &face->expression3, &face->modifier1,
                 &face->modifier3, &face->phoneme1, &face->phoneme3 }) {
            Clear(*keyframe);
        }
    }

    void RestoreFace(RE::Actor* actor)
    {
        if (!savedFace.saved) {
            return;
        }
        savedFace.saved = false;

        auto* face = actor->GetFaceGenAnimationData();
        if (!face) {
            return;
        }

        CopyIn(face->expressionKeyFrame, savedFace.expression);
        CopyIn(face->modifierKeyFrame, savedFace.modifier);
        CopyIn(face->phenomeKeyFrame, savedFace.phoneme);

        // never a saved blink, which would leave the eyes half shut until the next one
        OpenEyes(face);
        face->exprOverride = savedFace.exprOverride;
    }

    // places the third-person camera looking at a point along the heading (from +y towards +x), tilted down by the pitch, this far back.
    // FUCK's framing then sets the distance
    // the camera at eye, looking the given way (heading as the player's, pitch down)
    void PlaceCamera(RE::PlayerCamera* camera, const RE::NiPoint3& eye, float heading, float pitch)
    {
        auto* root = camera->cameraRoot.get();
        if (!root) {
            return;
        }

        // each axis is a column: right, forward (the way the camera looks), then up the screen
        const float c = std::cos(pitch);
        const float s = std::sin(pitch);
        const RE::NiPoint3 along{ std::sin(heading), std::cos(heading), 0.0f };
        const RE::NiPoint3 right{ along.y, -along.x, 0.0f };
        const RE::NiPoint3 forward{ along.x * c, along.y * c, -s };
        const RE::NiPoint3 up{ along.x * s, along.y * s, c };
        auto& rotate = root->local.rotate;
        for (int row = 0; row < 3; ++row) {
            rotate.entry[row][0] = right[row];
            rotate.entry[row][1] = forward[row];
            rotate.entry[row][2] = up[row];
        }
        root->local.translate = eye;

        RE::NiUpdateData data{};
        root->Update(data);
    }

    void AimCamera(RE::PlayerCamera* camera, const RE::NiPoint3& at, float heading, float pitch, float back)
    {
        const RE::NiPoint3 forward{ std::sin(heading) * std::cos(pitch), std::cos(heading) * std::cos(pitch), -std::sin(pitch) };
        PlaceCamera(camera, at - forward * back, heading, pitch);
    }

    // behind a horse on the move, a little above, looking down along the way it heads, so the framing starts from the same view however
    // the camera was aimed or the ground sloped
    void MoveCameraBehindMount(RE::Actor* mount, RE::Actor* rider, RE::PlayerCamera* camera)
    {
        auto* model = rider->Get3D(false);
        if (auto* head = model ? model->GetObjectByName("NPC Head [Head]") : nullptr) {
            AimCamera(camera, head->world.translate, mount->GetAngleZ(), 12.0f * RE::NI_PI / 180.0f, 400.0f);
        }
    }

    constexpr float FRONT_REACH  = 170.0f;                      // how far in front must be clear, about where a chest-up framing stands
    constexpr float FRONT_PITCH  = 6.0f * RE::NI_PI / 180.0f;   // looking down at the chest, as FUCK's own front view does
    constexpr float FRONT_BACK   = 300.0f;                      // where the camera starts, before the framing sets the distance

    // between the head and pelvis, or nullopt without either
    std::optional<RE::NiPoint3> ChestOf(RE::Actor* actor)
    {
        auto* model = actor->Get3D(false);
        auto* head = model ? model->GetObjectByName("NPC Head [Head]") : nullptr;
        auto* pelvis = model ? model->GetObjectByName("NPC Pelvis [Pelv]") : nullptr;
        if (!head || !pelvis) {
            return std::nullopt;
        }
        return (head->world.translate + pelvis->world.translate) * 0.5f;
    }

    // which way out from the chest is clear of walls and the like this far: straight ahead, else further round in steps up to a little past
    // the side, the given side first at each, or nullopt if none is
    std::optional<float> ClearFront(RE::Actor* actor, const RE::NiPoint3& chest, float facing, float side, float distance,
        std::initializer_list<const RE::TESObjectREFR*> ignore)
    {
        constexpr float STEP = 25.0f * RE::NI_PI / 180.0f;
        for (const float offset : { 0.0f, STEP * side, -STEP * side, 2.0f * STEP * side, -2.0f * STEP * side, 3.0f * STEP * side,
                 -3.0f * STEP * side, 4.0f * STEP * side, -4.0f * STEP * side }) {
            const float out = facing + offset;
            const RE::NiPoint3 reach = chest + RE::NiPoint3{ std::sin(out), std::cos(out), 0.0f } * distance;
            if (FUCK::IsLineClear(actor, chest, reach, ignore)) {
                return out;
            }
        }
        return std::nullopt;
    }

    // 1 when a point is round to the actor's left of where they face, else -1
    float SideOf(const RE::NiPoint3& chest, float facing, const RE::NiPoint3& point)
    {
        return std::remainder(std::atan2(point.x - chest.x, point.y - chest.y) - facing, 2.0f * RE::NI_PI) >= 0.0f ? 1.0f : -1.0f;
    }

    // the merchant from in front, or a clear front corner, the player's side first (at a tanning rack or a forge their front is up against
    // it), else past the player as they see them. the framing then sets the distance
    void AimAtMerchant(RE::Actor* merchant, RE::PlayerCharacter* player, RE::PlayerCamera* camera)
    {
        const auto chest = ChestOf(merchant);
        if (!chest) {
            return;
        }

        const RE::NiPoint3 from = player->GetPosition();
        const float facing = merchant->GetAngleZ();
        if (const auto out = ClearFront(merchant, *chest, facing, SideOf(*chest, facing, from), FRONT_REACH, { merchant, player })) {
            AimCamera(camera, *chest, *out + RE::NI_PI, FRONT_PITCH, FRONT_BACK);
            return;
        }

        AimCamera(camera, *chest, std::atan2(chest->x - from.x, chest->y - from.y), FRONT_PITCH, std::hypot(chest->x - from.x, chest->y - from.y) + 100.0f);
    }

    // whoever's pickpocketed, side on to the pair so the player stands beside them rather than in the way: the side the mark faces first,
    // else the other, else a corner behind the player, else straight past them. the framing then fits both
    void AimAtMark(RE::Actor* mark, RE::PlayerCharacter* player, RE::PlayerCamera* camera)
    {
        constexpr float SIDE   = RE::NI_PI / 2.0f;
        constexpr float CORNER = 35.0f * RE::NI_PI / 180.0f;
        constexpr float PITCH  = 10.0f * RE::NI_PI / 180.0f;

        const auto chest = ChestOf(mark);
        if (!chest) {
            return;
        }

        const RE::NiPoint3 from = player->GetPosition();
        const float toPlayer = std::atan2(from.x - chest->x, from.y - chest->y);
        const float frontSide = std::remainder(mark->GetAngleZ() - toPlayer, 2.0f * RE::NI_PI) >= 0.0f ? 1.0f : -1.0f;

        for (const float offset : { SIDE * frontSide, -SIDE * frontSide, CORNER * frontSide, -CORNER * frontSide, 0.0f }) {
            const float out = toPlayer + offset;
            const RE::NiPoint3 reach = *chest + RE::NiPoint3{ std::sin(out), std::cos(out), 0.0f } * FRONT_REACH;
            if (offset == 0.0f || FUCK::IsLineClear(mark, *chest, reach, { mark, player })) {
                AimCamera(camera, *chest, out + RE::NI_PI, PITCH, FRONT_BACK);
                return;
            }
        }
    }

    // about how far back the framing puts the camera from the chest: the body's height, or the chest up, filling the framing at the FOV,
    // and a little more, so the camera's kept off a wall rather than only short of it
    float FramingReach(bool upperBody)
    {
        constexpr float WHOLE_BODY = 160.0f;  // head to toe, with FUCK's room round it
        constexpr float UPPER_BODY = 80.0f;
        constexpr float CLEARANCE  = 40.0f;
        constexpr float RADIANS    = RE::NI_PI / 180.0f;

        const ImVec2 display = FUCK::GetDisplaySize();
        const float  aspect  = display.y > 0.0f ? display.x / display.y : NORMAL_ASPECT;
        const float  tanHalf = std::tan(std::clamp(Settings::values.startFov, 1.0f, 170.0f) * 0.5f * RADIANS) / aspect;
        const float  height  = upperBody ? UPPER_BODY : WHOLE_BODY;
        return std::clamp(height / (2.0f * tanHalf * FovZoom()), 100.0f, 600.0f) + CLEARANCE;
    }

    // the view carried on from the game's camera, turned round the one shown when a wall stands between them and where the framing will
    // put the camera, as hiding it to see through would show the room beyond. the nearest clear way round, the camera's side first,
    // else left as it is.
    // a steep look is eased off first: from first person the third-person camera starts on the eyes' pitch, often down at a chest, which
    // would put the framed camera high up behind them and carry it up into the wall or ceiling as they stand
    void AimClearOfWalls(RE::Actor* subject, RE::PlayerCamera* camera, float reach, std::initializer_list<const RE::TESObjectREFR*> ignore)
    {
        constexpr float STEP      = 25.0f * RE::NI_PI / 180.0f;
        constexpr int   STEPS     = 4;  // up to 100 degrees round either way
        constexpr float MOST_DOWN = 30.0f * RE::NI_PI / 180.0f;
        constexpr float MOST_UP   = 15.0f * RE::NI_PI / 180.0f;

        auto*      root  = camera->cameraRoot.get();
        const auto chest = ChestOf(subject);
        if (!root || !chest) {
            return;
        }

        // where the camera looks from, and how steeply
        const auto&        rotate  = root->local.rotate;
        const RE::NiPoint3 forward{ rotate.entry[0][1], rotate.entry[1][1], rotate.entry[2][1] };
        const float        looked  = -std::asin(std::clamp(forward.z, -1.0f, 1.0f));
        const float        pitch   = std::clamp(looked, -MOST_UP, MOST_DOWN);
        const float        out     = std::atan2(-forward.x, -forward.y);  // from the chest back towards the camera
        const auto         clear   = [&](float a_out) {
            const RE::NiPoint3 back{ std::sin(a_out) * std::cos(pitch), std::cos(a_out) * std::cos(pitch), std::sin(pitch) };
            return FUCK::IsLineClear(subject, *chest, *chest + back * reach, ignore);
        };
        if (clear(out)) {
            if (pitch != looked) {
                AimCamera(camera, *chest, out + RE::NI_PI, pitch, reach);
            }
            return;
        }

        const float side = SideOf(*chest, subject->GetAngleZ(), root->world.translate);
        for (int step = 1; step <= STEPS; ++step) {
            for (const float way : { side, -side }) {
                const float turned = out + way * STEP * static_cast<float>(step);
                if (clear(turned)) {
                    AimCamera(camera, *chest, turned + RE::NI_PI, pitch, reach);
                    return;
                }
            }
        }
    }

    // a bench camera set by hand, from the player's chest and facing: right, forward and up, then round (clockwise from above) and down in
    // degrees
    struct BenchShot
    {
        float right;
        float forward;
        float up;
        float round;
        float down;
    };

    // every bench view on a wide screen, turned this far further clockwise round the player's chest from above, a smelter's this much
    // less. a smelter's turned back a little at 16:9 too
    constexpr float BENCH_ORBIT          = 5.0f * RE::NI_PI / 180.0f;
    constexpr float SMELTER_ORBIT_BACK   = 17.0f * RE::NI_PI / 180.0f;
    constexpr float SMELTER_ORBIT_NORMAL = -3.0f * RE::NI_PI / 180.0f;

    float BenchOrbit()
    {
        const float wide = WideShare();
        return atSmelter ? SMELTER_ORBIT_NORMAL + (BENCH_ORBIT - SMELTER_ORBIT_BACK - SMELTER_ORBIT_NORMAL) * wide : BENCH_ORBIT * wide;
    }

    constexpr BenchShot WORKBENCH_SHOT  { 112.0f, -66.2f, 57.2f, -66.4f, 30.0f };  // also the anvil, and any bench without its own camera
    constexpr BenchShot GRINDSTONE_SHOT { 102.2f, -47.0f, 57.7f, -77.1f, 30.0f };
    constexpr BenchShot ALCHEMY_LAB_SHOT{ 130.4f, -66.6f, 34.9f, -70.8f, 21.5f };  // free-standing, not on a desk
    constexpr BenchShot ENCHANTER_SHOT  { 96.1f, -124.7f, 10.3f, -45.0f, 10.2f };  // free-standing, not on a desk

    RE::TESFurniture* GetWorkbench(RE::Actor* actor, RE::NiPointer<RE::TESObjectREFR>* ref = nullptr)
    {
        auto bench = actor->GetOccupiedFurniture().get();
        auto* base = bench ? bench->GetBaseObject() : nullptr;
        auto* furniture = base ? base->As<RE::TESFurniture>() : nullptr;
        if (!furniture || furniture->workBenchData.benchType.underlying() == 0) {
            return nullptr;
        }
        if (ref) {
            *ref = bench;
        }
        return furniture;
    }

    // how a workbench is shown. the grindstone, a freestanding alchemy lab or enchanter, and any other bench without its own camera get
    // a hand-set view (shot) with no framing. the rest start from their camera, turned 45 degrees anticlockwise around the player (25
    // for an alchemy lab or enchanter on a desk, framed from the chest up), and ease into the framing near the list. all then orbit
    // by BenchOrbit
    struct BenchView
    {
        RE::NiTransform game;  // the game's camera as the menu opened
        std::optional<BenchShot> shot;
        bool ownCamera = false;  // the bench animation's
        bool desk = false;       // an alchemy lab or enchanter on a desk
    };

    RE::TESObjectREFR* RefOf(RE::TESObjectREFR* ref) { return ref; }
    RE::TESObjectREFR* RefOf(RE::TESObjectREFR& ref) { return &ref; }

    // finds the nearest staff enchanter in reach, as the staff enchanting mod opens its menu without the player using the bench
    RE::TESFurniture* FindStaffEnchanter(RE::PlayerCharacter* player, RE::NiPointer<RE::TESObjectREFR>* ref)
    {
        constexpr float REACH = 300.0f;

        RE::TESFurniture* found = nullptr;
        float nearest = REACH;
        const RE::NiPoint3 from = player->GetPosition();
        RE::TES::GetSingleton()->ForEachReferenceInRange(player, REACH, [&](auto&& a_ref) {
            RE::TESObjectREFR* candidate = RefOf(a_ref);  // typed, so the As below isn't called on a dependent type
            auto* base = candidate ? candidate->GetBaseObject() : nullptr;
            auto* furniture = base ? base->As<RE::TESFurniture>() : nullptr;
            if (furniture && furniture->HasKeywordString("DLC2StaffEnchanter")) {
                if (const float distance = candidate->GetPosition().GetDistance(from); distance < nearest) {
                    nearest = distance;
                    found = furniture;
                    *ref = RE::NiPointer<RE::TESObjectREFR>(candidate);
                }
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });
        return found;
    }

    BenchView GetBenchView(RE::PlayerCharacter* player, RE::PlayerCamera* camera, bool staffMenu)
    {
        using BenchType = RE::TESFurniture::WorkBenchData::BenchType;

        // a desk's alchemy lab or enchanter sits up on it, its bottom at least this far above the player's feet
        constexpr float ON_A_DESK = 30.0f;

        BenchView view;
        view.game = camera->cameraRoot->world;
        const auto state = camera->currentState->id;
        view.ownCamera = state == RE::CameraState::kAnimated || state == RE::CameraState::kPCTransition;

        RE::NiPointer<RE::TESObjectREFR> bench;
        auto* furniture = GetWorkbench(player, &bench);
        if (!furniture && staffMenu) {
            furniture = FindStaffEnchanter(player, &bench);
        }
        if (furniture) {
            const auto type = static_cast<BenchType>(furniture->workBenchData.benchType.underlying());
            const bool alchemy = type == BenchType::kAlchemy || type == BenchType::kAlchemyExperiment;
            // Dragonborn's staff enchanter is a create-object bench, so it's found by its recipes' keyword and treated as an enchanter
            const bool staff      = furniture->HasKeywordString("DLC2StaffEnchanter");
            const bool enchanting = type == BenchType::kEnchanting || type == BenchType::kEnchantingExperiment || staff;
            const float bottom = bench->GetPositionZ() + static_cast<float>(furniture->boundData.boundMin.z) * bench->GetScale();
            const bool onFloor = bottom - player->GetPositionZ() < ON_A_DESK;

            view.desk = (alchemy || enchanting) && !onFloor;
            if (alchemy && onFloor) {
                view.shot = ALCHEMY_LAB_SHOT;
            } else if (enchanting && onFloor) {
                view.shot = ENCHANTER_SHOT;
            } else if (type == BenchType::kSmithingWeapon) {
                view.shot = GRINDSTONE_SHOT;
            }
        }
        if (!view.shot && !view.ownCamera && !view.desk) {
            view.shot = WORKBENCH_SHOT;
        }
        return view;
    }

    // a hand-set view returns how far the frame shift slides it per unit, in game units, to move it by later. 0 for the others
    float PlaceBenchCamera(RE::PlayerCharacter* player, RE::PlayerCamera* camera, const BenchView& view)
    {
        auto* root = camera->cameraRoot.get();
        const auto chest = ChestOf(player);
        if (!root || !chest) {
            return 0.0f;
        }

        const float facing = player->GetAngleZ();
        if (const auto& shot = view.shot) {
            constexpr float RADIANS = RE::NI_PI / 180.0f;
            const RE::NiPoint3 ahead{ std::sin(facing), std::cos(facing), 0.0f };
            const RE::NiPoint3 right{ std::cos(facing), -std::sin(facing), 0.0f };
            const float        orbit = BenchOrbit();
            const RE::NiPoint3 away  = right * shot->right + ahead * shot->forward;
            const float        c     = std::cos(orbit);
            const float        s     = std::sin(orbit);
            const RE::NiPoint3 eye   = *chest + RE::NiPoint3{ away.x * c + away.y * s, away.y * c - away.x * s, shot->up };
            PlaceCamera(camera, eye, facing + shot->round * RADIANS + orbit, shot->down * RADIANS);

            // slid horizontally or vertically by the frame shifts, as framed views are. the shifts are in half the screen's height, so
            // it's that much of the view's height where the chest is
            auto* worldCamera = RE::Main::WorldRootCamera();
            const float tanHalfHeight = worldCamera ? worldCamera->GetRuntimeData2().viewFrustum.fTop : 0.0f;
            const auto& rotate = root->local.rotate;
            const RE::NiPoint3 across{ rotate.entry[0][0], rotate.entry[1][0], rotate.entry[2][0] };
            const RE::NiPoint3 forward{ rotate.entry[0][1], rotate.entry[1][1], rotate.entry[2][1] };
            const RE::NiPoint3 up{ rotate.entry[0][2], rotate.entry[1][2], rotate.entry[2][2] };
            const float depth = (*chest - eye).Dot(forward);
            if (tanHalfHeight <= 0.0f || depth <= 1.0f) {
                return 0.0f;
            }
            const float perShift = depth * tanHalfHeight;
            const float shiftX = GetFrameShift();
            const float shiftY = Settings::values.frameShiftY;
            if (shiftX != 0.0f || shiftY != 0.0f) {
                root->local.translate -= across * (shiftX * perShift) + up * (shiftY * perShift);
                RE::NiUpdateData data{};
                root->Update(data);
            }
            return perShift;
        }

        // anticlockwise round the chest from above, less the orbit
        const float angle = (view.desk ? 25.0f : 45.0f) * RE::NI_PI / 180.0f - BenchOrbit();
        RE::NiMatrix3 turn;
        turn.entry[0][0] = std::cos(angle);
        turn.entry[0][1] = -std::sin(angle);
        turn.entry[0][2] = 0.0f;
        turn.entry[1][0] = std::sin(angle);
        turn.entry[1][1] = std::cos(angle);
        turn.entry[1][2] = 0.0f;
        turn.entry[2][0] = 0.0f;
        turn.entry[2][1] = 0.0f;
        turn.entry[2][2] = 1.0f;

        root->local.rotate = turn * view.game.rotate;
        root->local.translate = *chest + turn * (view.game.translate - *chest);
        RE::NiUpdateData data{};
        root->Update(data);
        return 0.0f;
    }

    // who the player's talking to, or nullptr
    RE::Actor* GetConversationPartner()
    {
        auto* topics = RE::MenuTopicManager::GetSingleton();
        auto ref = topics ? topics->speaker.get() : RE::NiPointer<RE::TESObjectREFR>{};
        if (!ref && topics) {
            ref = topics->lastSpeaker.get();
        }
        return ref ? ref->As<RE::Actor>() : nullptr;
    }

    bool HideApparelPreviewItems()
    {
        return Settings::CanHideApparelPreviewItems() && Settings::values.hideAppPrevItems;
    }

    bool HasApparelPreview()
    {
        static const bool installed = GetModuleHandleW(L"ApparelPreview.dll") != nullptr;
        return installed;
    }

    // Apparel Preview puts a piece on the player without equipping it, so a slot showing armour they aren't wearing (nor their skin) is
    // a preview. only with ApparelPreview.dll loaded
    bool IsApparelPreviewing()
    {
        if (!HasApparelPreview()) {
            return false;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        const auto& biped = player->GetBiped(false);
        if (!biped) {
            return false;
        }
        // read in place, as GetWornArmor copies every piece of armour they own each time it's asked
        std::vector<const RE::TESForm*> worn{ player->GetSkin() };
        if (const auto* changes = player->GetInventoryChanges(); changes && changes->entryList) {
            for (const auto* entry : *changes->entryList) {
                if (entry && entry->object && entry->object->IsArmor() && entry->IsWorn()) {
                    worn.push_back(entry->object);
                }
            }
        }
        constexpr std::uint32_t ARMOR_SLOTS = 32;
        for (std::uint32_t i = 0; i < ARMOR_SLOTS; ++i) {
            const auto* item = biped->objects[i].item;
            if (item && item->IsArmor() && std::ranges::find(worn, item) == worn.end()) {
                return true;
            }
        }
        return false;
    }

    constexpr const char* SHADE_PATH = "_root.SPII_Shade";

    // dark edges round the menu, clear in the middle, under everything the menu draws
    void CreateShade(RE::GFxMovieView* view)
    {
        RE::GFxValue root;
        if (!view->GetVariable(&root, "_root") || !root.IsDisplayObject()) {
            return;
        }

        RE::GFxValue shade;
        const std::array<RE::GFxValue, 2> args{ RE::GFxValue("SPII_Shade"), RE::GFxValue(-16384.0) };
        if (!root.Invoke("createEmptyMovieClip", &shade, args) || !shade.IsDisplayObject()) {
            return;
        }

        const auto   frame  = view->GetVisibleFrameRect();
        const double width  = frame.right - frame.left;
        const double height = frame.bottom - frame.top;

        RE::GFxValue colors;
        RE::GFxValue alphas;
        RE::GFxValue ratios;
        view->CreateArray(&colors);
        view->CreateArray(&alphas);
        view->CreateArray(&ratios);
        for (const auto [alpha, ratio] : { std::pair{ 0.0, 110.0 }, std::pair{ 85.0, 255.0 } }) {
            colors.PushBack(RE::GFxValue(0.0));
            alphas.PushBack(RE::GFxValue(alpha));
            ratios.PushBack(RE::GFxValue(ratio));
        }

        RE::GFxValue box;
        view->CreateObject(&box);
        box.SetMember("matrixType", RE::GFxValue("box"));
        box.SetMember("x", RE::GFxValue(static_cast<double>(frame.left)));
        box.SetMember("y", RE::GFxValue(static_cast<double>(frame.top)));
        box.SetMember("w", RE::GFxValue(width));
        box.SetMember("h", RE::GFxValue(height));
        box.SetMember("r", RE::GFxValue(0.0));

        shade.Invoke("beginGradientFill", std::array<RE::GFxValue, 5>{ RE::GFxValue("radial"), colors, alphas, ratios, box });
        shade.Invoke("moveTo", std::array<RE::GFxValue, 2>{ RE::GFxValue(static_cast<double>(frame.left)),  RE::GFxValue(static_cast<double>(frame.top)) });
        shade.Invoke("lineTo", std::array<RE::GFxValue, 2>{ RE::GFxValue(static_cast<double>(frame.right)), RE::GFxValue(static_cast<double>(frame.top)) });
        shade.Invoke("lineTo", std::array<RE::GFxValue, 2>{ RE::GFxValue(static_cast<double>(frame.right)), RE::GFxValue(static_cast<double>(frame.bottom)) });
        shade.Invoke("lineTo", std::array<RE::GFxValue, 2>{ RE::GFxValue(static_cast<double>(frame.left)),  RE::GFxValue(static_cast<double>(frame.bottom)) });
        shade.Invoke("lineTo", std::array<RE::GFxValue, 2>{ RE::GFxValue(static_cast<double>(frame.left)),  RE::GFxValue(static_cast<double>(frame.top)) });
        shade.Invoke("endFill");
    }

    // nobody near has noticed the player, by the game's own detection (what papyrus IsDetectedBy reads). followers don't count, as they
    // always know where the player is
    bool IsUnseen(RE::PlayerCharacter* player)
    {
        auto* processes = RE::ProcessLists::GetSingleton();
        if (!processes) {
            return true;
        }
        for (const auto& handle : processes->highActorHandles) {
            const auto actor = handle.get();
            if (actor && !actor->IsDead() && !actor->IsPlayerTeammate() && actor->RequestDetectionLevel(player) > 0) {
                return false;
            }
        }
        return true;
    }

    // who the barter menu is with, if they're in view to show
    RE::Actor* GetMerchant()
    {
        const auto ref = RE::TESObjectREFR::LookupByHandle(RE::BarterMenu::GetTargetRefHandle());
        auto* merchant = ref ? ref->As<RE::Actor>() : nullptr;
        if (!merchant) {
            merchant = GetConversationPartner();
        }
        return merchant && merchant->Get3D(false) ? merchant : nullptr;
    }

    // whether Immersive HUD's global that hides the sneak eye is set, which the vignette stands in for in a menu. by its editor ID, which
    // globals keep, so it's found wherever it's defined. none without the mod
    bool SneakEyeDisabled()
    {
        static auto* global = RE::TESForm::LookupByEditorID<RE::TESGlobal>("iHUD_DisableSneak");
        return global && global->value != 0.0f;
    }

    // whether Immersive Interactions, in its Force 3rd Person camera mode, will put the player back in first person once its looting
    // animation's done, which it does a frame or two after the menu closes. none without the mod
    bool InteractionsReturnsToFirstPerson()
    {
        static const auto global = [](RE::FormID id) {
            auto* data = RE::TESDataHandler::GetSingleton();
            return data ? data->LookupForm<RE::TESGlobal>(id, "ImmersiveInteractions.esp") : nullptr;
        };
        static auto* forceThird = global(0x03D405);  // AR_ThirdPerson
        static auto* returnTo1st = global(0x0DF44A);  // AR_ReturnTo1st
        return forceThird && returnTo1st && forceThird->value == 1.0f && returnTo1st->value == 1.0f;
    }

    // Improved Camera's first person is the third-person camera zoomed into the head, which it then runs as first person
    constexpr float IMPROVED_CAMERA_ZOOM = -0.275f;

    RE::ThirdPersonState* ImprovedCameraFirstPerson(RE::PlayerCamera* camera)
    {
        static const bool installed = GetModuleHandleW(L"ImprovedCameraSE.dll") != nullptr;
        auto*             state     = camera->currentState.get();
        if (!installed || !state || state->id != RE::CameraState::kThirdPerson) {
            return nullptr;
        }
        auto* third = static_cast<RE::ThirdPersonState*>(state);
        return third->targetZoomOffset == IMPROVED_CAMERA_ZOOM ? third : nullptr;
    }

    // the game's own field of view, from its ini
    float GetDefaultWorldFOV(float fallback)
    {
        for (auto* ini : { static_cast<RE::INISettingCollection*>(RE::INIPrefSettingCollection::GetSingleton()), RE::INISettingCollection::GetSingleton() }) {
            if (auto* setting = ini ? ini->GetSetting("fDefaultWorldFOV:Display") : nullptr) {
                return setting->GetFloat();
            }
        }
        return fallback;
    }

    template <class T>
    struct PerspectiveHook
    {
        static void Update(T* a_this, RE::BSTSmartPointer<RE::TESCameraState>& a_nextState)
        {
            _Update(a_this, a_nextState);
            MenuCamera::GetSingleton()->OnPerspectiveUpdate(std::is_same_v<T, RE::FirstPersonState>);
        }

        static void Install()
        {
            REL::Relocation<std::uintptr_t> vtbl{ T::VTABLE[0] };
            _Update = vtbl.write_vfunc(0x3, Update);
        }

        static inline REL::Relocation<decltype(Update)> _Update;
    };

    // FUCK-RACE's RaceSexMenu hook: runs every frame, even while the game is paused
    template <class T>
    struct AdvanceMovieHook
    {
        static void AdvanceMovie(T* a_this, float a_interval, std::uint32_t a_currentTime)
        {
            _AdvanceMovie(a_this, a_interval, a_currentTime);
            ItemDisplay::Update(a_this->uiMovie.get());
            if constexpr (std::is_same_v<T, RE::ContainerMenu>) {
                MenuCamera::GetSingleton()->RetryContainerStart();
            }
            MenuCamera::GetSingleton()->Update(a_interval);
        }

        static void Install()
        {
            REL::Relocation<std::uintptr_t> vtbl{ T::VTABLE[0] };
            _AdvanceMovie = vtbl.write_vfunc(0x5, AdvanceMovie);
        }

        static inline REL::Relocation<decltype(AdvanceMovie)> _AdvanceMovie;
    };

    // the staff enchanting mod's crafting menu is its own class in its own plugin, so its vtable is hooked when it first opens
    struct StaffMenuHook
    {
        using AdvanceMovieFunc = void (*)(RE::IMenu*, float, std::uint32_t);

        static void AdvanceMovie(RE::IMenu* a_this, float a_interval, std::uint32_t a_currentTime)
        {
            _AdvanceMovie(a_this, a_interval, a_currentTime);
            ItemDisplay::Update(a_this->uiMovie.get());
            MenuCamera::GetSingleton()->Update(a_interval);
        }

        static void Install(RE::IMenu* a_menu)
        {
            if (_AdvanceMovie || !a_menu) {
                return;
            }
            auto* vtbl = *reinterpret_cast<std::uintptr_t**>(a_menu);
            _AdvanceMovie = reinterpret_cast<AdvanceMovieFunc>(vtbl[0x5]);
            REL::safe_write(reinterpret_cast<std::uintptr_t>(&vtbl[0x5]), reinterpret_cast<std::uintptr_t>(&AdvanceMovie));
        }

        static inline AdvanceMovieFunc _AdvanceMovie = nullptr;
    };

    // the game doesn't tell the player's animation graph about an equip while paused, so the old weapon's idle would stay until the menu closed.
    // it's let through while the player is shown, as their animation runs here. other actors are always told. found by Menu Studio
    struct EquipNotifyHook
    {
        // the player's check before telling the graph, which is false while paused. CommonLib declares it void
        static bool CanNotify(RE::PlayerCharacter* a_this)
        {
            auto* camera = MenuCamera::GetSingleton();
            return (camera->IsActive() && camera->GetSubject() == a_this) || _CanNotify(a_this);
        }

        static void Install()
        {
            REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_PlayerCharacter[0] };
            _CanNotify = vtbl.write_vfunc(0xB3, CanNotify);
        }

        static inline REL::Relocation<decltype(CanNotify)> _CanNotify;
    };

    // adjusts the open 3D book model live when settings change while BookMenu is open, and runs the camera for a book read in the world,
    // and for one read from an item menu, which closes that menu while the book's open
    struct BookMenuHook {
        static void AdvanceMovie(RE::BookMenu* a_this, float a_interval, std::uint32_t a_currentTime) {
            _AdvanceMovie(a_this, a_interval, a_currentTime);
            ItemDisplay::UpdateBookModel(a_this);
            if (auto* camera = MenuCamera::GetSingleton();
                camera->IsShowing(RE::BookMenu::MENU_NAME) || (camera->IsActive() && EventProcessor::GetSingleton()->IsBookOverMenu())) {
                camera->Update(a_interval);
            }
        }

        static void Install() {
            REL::Relocation<std::uintptr_t> vtbl{RE::BookMenu::VTABLE[0]};
            _AdvanceMovie = vtbl.write_vfunc(0x5, AdvanceMovie);
        }

        static inline REL::Relocation<decltype(AdvanceMovie)> _AdvanceMovie;
    };
}

void MenuCamera::InstallHooks()
{
    PerspectiveHook<RE::FirstPersonState>::Install();
    PerspectiveHook<RE::ThirdPersonState>::Install();
    AdvanceMovieHook<RE::InventoryMenu>::Install();
    AdvanceMovieHook<RE::MagicMenu>::Install();
    AdvanceMovieHook<RE::BarterMenu>::Install();
    AdvanceMovieHook<RE::ContainerMenu>::Install();
    AdvanceMovieHook<RE::CraftingMenu>::Install();
    AdvanceMovieHook<RE::GiftMenu>::Install();
    EquipNotifyHook::Install();
    BookMenuHook::Install();

    logger::info("[MenuCamera] Installed camera state and menu hooks.");
}

// hooks a mod's menu that has a class of its own, when it first opens
void MenuCamera::HookMenu(std::string_view menuName)
{
    if (menuName == Settings::STAFF_CRAFTING_MENU) {
        StaffMenuHook::Install(RE::UI::GetSingleton()->GetMenu(menuName).get());
    }
}

void MenuCamera::SetCacheFrozen(bool frozen)
{
    cacheFrozen = frozen;
}

bool MenuCamera::IsActive() const
{
    return active;
}

bool MenuCamera::IsShowing(std::string_view menuName) const
{
    return active && shownMenu == menuName;
}

// false while another plugin's camera has ours paused
bool MenuCamera::HasCamera()
{
    return active && FUCK::IsCameraSessionActive(this);
}

// the player, or the follower whose inventory is open
RE::Actor* MenuCamera::GetSubject() const
{
    if (const auto shown = follower.get()) {
        return shown.get();
    }
    return RE::PlayerCharacter::GetSingleton();
}

// not the third person the game switches to for a workbench's animation, so a crafting menu opened from first person goes back to it,
// once the player's left the bench
void MenuCamera::OnPerspectiveUpdate(bool firstPerson)
{
    // something switched to first person while they're shown, as Immersive Interactions does as its looting animation ends, still in
    // the menu with Skyrim Souls unless its Unpaused Menus Support is on. back to third person, and to first person as the menu closes
    if (active && firstPerson && !furnitureBase && !std::exchange(leavingFirstPerson, true)) {
        restoreFirstPerson = true;
        SKSE::GetTaskInterface()->AddTask([this] {
            leavingFirstPerson = false;
            auto* camera = RE::PlayerCamera::GetSingleton();
            if (active && camera && camera->currentState && camera->currentState->id == RE::CameraState::kFirstPerson) {
                camera->SetState(camera->cameraStates[RE::CameraState::kThirdPerson].get());
                camera->Update();
            }
        });
    }
    if (active) {
        return;
    }
    if (firstPerson) {
        firstPersonAt = std::chrono::steady_clock::now();
    }

    auto* player = RE::PlayerCharacter::GetSingleton();
    const bool atWorkbench = GetWorkbench(player) != nullptr;
    if (firstPersonAfterBench && (firstPerson || !atWorkbench)) {
        firstPersonAfterBench = false;
        if (!firstPerson) {
            SKSE::GetTaskInterface()->AddTask([] {
                auto* camera = RE::PlayerCamera::GetSingleton();
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (player && camera && !MenuCamera::GetSingleton()->IsActive() && !player->IsOnMount() && !GetWorkbench(player) &&
                    camera->currentState && camera->currentState->id == RE::CameraState::kThirdPerson) {
                    MenuCamera::GetSingleton()->EnterFirstPerson(camera);
                }
            });
        }
    }

    if (!cacheFrozen && (firstPerson || !atWorkbench)) {
        cachedFirstPerson = firstPerson;
    }
}

void MenuCamera::Start(std::string_view menuName)
{
    retryContainer = false;
    if (active) {
        // Inventory and magic share a view. A bench needs its own subject, base and framing.
        if (menuName != shownMenu && (Settings::IsCraftingMenu(menuName) || Settings::IsCraftingMenu(shownMenu))) {
            previewShowsPlayer = false;
            previewOffFor = 0.0f;
            ApplyItemHiding();
            Restart(std::string(menuName));
        }
        return;
    }

    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (!player || !camera || !camera->currentState) {
        return;
    }

    // not while sitting down or getting up, and lying down only with GoToBed. a rider counts as sitting to the game, so riding is told apart
    // from a seat, and lying down is told from the pose, as a bed can report either state
    const auto sitSleep = player->AsActorState()->GetSitSleepState();
    const bool mounted = player->IsOnMount();
    const bool inFurniture = !mounted && (sitSleep == RE::SIT_SLEEP_STATE::kIsSitting || sitSleep == RE::SIT_SLEEP_STATE::kIsSleeping);
    const bool lying = inFurniture && FUCK::IsLyingDown(player);
    const bool sitting = inFurniture && !lying;
    const bool settled = sitSleep == RE::SIT_SLEEP_STATE::kNormal || sitSleep == RE::SIT_SLEEP_STATE::kIsSitting || sitSleep == RE::SIT_SLEEP_STATE::kIsSleeping;
    // a looting animation (Immersive Interactions' kneel at a chest) can report a sit state it's part way into though there's no seat, which
    // there's no camera of its own to wait out in third person, so the framing follows it from the start
    const bool idlePose = menuName == RE::ContainerMenu::MENU_NAME && camera->currentState->id == RE::CameraState::kThirdPerson &&
                          !player->GetOccupiedFurniture().get();
    const bool allowed = (settled || idlePose) && (!lying || Settings::CanLieDown());
    // the furniture and free cameras aren't the player's own, so switching either to third person would break it. a crafting menu keeps the
    // furniture camera, with FUCK over it (furnitureBase)
    const bool crafting = Settings::IsCraftingMenu(menuName);
    auto*      workbench = crafting ? GetWorkbench(player) : nullptr;
    atSmelter            = workbench && workbench->HasKeywordString("CraftingSmelter");
    const bool atFurnitureCamera = camera->currentState->id == RE::CameraState::kFurniture;
    const bool ownCamera = camera->IsInFreeCameraMode() || (atFurnitureCamera && !crafting);
    // nor while a script holds the view, as in a scene
    const auto* controls = RE::PlayerControls::GetSingleton();
    const bool scripted = controls && controls->data.povScriptMode;
    // and in combat only if asked
    const bool fighting = !Settings::values.showInCombat && player->IsInCombat();
    // a script can hold the view in third person through an animation, as Immersive Interactions does looting and sitting cross-legged to
    // wait. already in third person there's no switch of its to wait out, so the camera's taken over at once, easing in from the game's
    // view rather than holding it till the script lets go
    const bool container   = menuName == RE::ContainerMenu::MENU_NAME;
    const bool thirdPerson = camera->currentState->id == RE::CameraState::kThirdPerson;
    const bool waitScript  = scripted && !thirdPerson;
    const bool easeIn      = std::exchange(retried, false) || (scripted && !waitScript);
    if (!allowed || ownCamera || waitScript || fighting) {
        // Looting animations may briefly own the view or be partway into their pose when the container opens.
        retryContainer = menuName == RE::ContainerMenu::MENU_NAME && !fighting && !lying && (!settled || scripted);
        return;
    }
    furnitureBase = atFurnitureCamera;

    // at a workbench (see BenchView)
    const bool staffMenu = menuName == Settings::STAFF_CRAFTING_MENU;
    const auto bench = crafting && !furnitureBase && camera->cameraRoot ? std::optional{ GetBenchView(player, camera, staffMenu) } : std::nullopt;
    benchPlaced      = bench && bench->shot;
    benchFraming     = bench && (bench->ownCamera || bench->desk);

    playerAngleX = player->GetAngleX();
    playerAngleZ = player->GetAngleZ();
    endAngleZ    = playerAngleZ;
    shownMenu = menuName;

    // in a follower's inventory the follower is shown instead, through the player's camera, as is whoever's given a gift, in barter the
    // merchant, and pickpocketing, whoever's being robbed
    const bool gift      = menuName == RE::GiftMenu::MENU_NAME;
    auto* shownFollower = container ? Settings::GetFollower() : gift ? Settings::GetGiftRecipient() : nullptr;
    shadeAllowed = menuName != RE::BarterMenu::MENU_NAME && !shownFollower;
    auto* shownMerchant = menuName == RE::BarterMenu::MENU_NAME && Settings::values.showMerchant && !previewShowsPlayer ? GetMerchant() : nullptr;
    auto* shownVictim = container ? Settings::GetPickpocketed() : nullptr;
    auto* shownOther = shownFollower ? shownFollower : shownMerchant ? shownMerchant : shownVictim;
    follower = shownOther ? shownOther->GetHandle() : RE::ActorHandle{};
    followerAngleZ = shownOther ? shownOther->GetAngleZ() : 0.0f;
    auto* subject = shownOther ? shownOther : static_cast<RE::Actor*>(player);

    // the player out of the way of a merchant or follower shown, as they stand right in front. not pickpocketing, where they're seen
    // sneaking up, and can follow someone walking off with skyrim souls
    merchantShown = shownMerchant != nullptr;
    hidingPlayer = merchantShown || shownFollower;
    if (hidingPlayer) {
        HidePlayer();
    }

    // nothing's hidden round a merchant, whose counter is part of the view, nor whoever's pickpocketed, as the player's crept up to them
    // where they can be seen
    const bool keepObstructions = merchantShown || shownVictim || crafting;

    // the player's face eases to neutral and goes back after. anyone else's is settled in a paused menu, along with anyone held or talked
    // to below, and otherwise left to the game
    const auto menu = RE::UI::GetSingleton()->GetMenu(menuName);
    const bool pausing = menu && menu->PausesGame();
    if (subject == player) {
        NeutralFace(subject);
    } else if (pausing) {
        SettleFace(subject);
    }

    // the player on foot, in a paused menu, on a graph of their own that holds still, so their speed reads as stopped below
    if (pausing && subject == player && !mounted && !inFurniture && !crafting) {
        MenuPose::Begin(menuName);
    }

    bool moving = false;
    if (auto* process = player->GetActorRuntimeData().currentProcess) {
        process->ClearActionHeadtrackTarget(true);

        // they carry on moving, as with skyrim souls they can walk on through the menu, and a paused menu keeps their run going
        moving = process->middleHigh && process->middleHigh->currentMovementSpeed > MOVING_SPEED;
    }

    // a horse on the move counts too. a flying mount (a dragon) is left out: it flies itself and is always moving, so counting it would
    // keep the view behind the rider every time
    RE::NiPointer<RE::Actor> ridden;
    const auto* riddenRace = mounted && player->GetMount(ridden) && ridden ? ridden->GetRace() : nullptr;
    if (riddenRace && riddenRace->data.flags.none(RE::RACE_DATA::Flag::kFlies)) {
        if (auto* process = ridden->GetActorRuntimeData().currentProcess; process && process->middleHigh) {
            moving = moving || process->middleHigh->currentMovementSpeed > MOVING_SPEED;
        }
    }

    // EnterThirdPerson minus its zoom reset, fov read after the tab camera restores it. first person as it was before, as the switch can
    // reach the perspective cache
    const bool fromFirstPerson = cachedFirstPerson;
    const auto state = camera->currentState->id;
    const bool ridingCamera = mounted || state == RE::CameraState::kMount || state == RE::CameraState::kDragon;
    if (ridingCamera || furnitureBase) {
        if (restarting && furnitureBase && restoreFirstPerson) {
            firstPersonAfterBench = true;
        }
        restoreFirstPerson = false;
    } else if (!restarting) {
        // and when Immersive Interactions took them out of first person for its looting animation just now, as it'd put them back a
        // frame or two after the close, after the third-person view had shown. going back with the close, its own switch does nothing
        constexpr auto JUST_NOW = std::chrono::seconds(3);
        const bool forLooting = menuName == RE::ContainerMenu::MENU_NAME && std::chrono::steady_clock::now() - firstPersonAt < JUST_NOW &&
                                InteractionsReturnsToFirstPerson();
        // Improved Camera's zoomed out to a third-person one, so it lets go of the camera for the menu
        auto* improved     = ImprovedCameraFirstPerson(camera);
        restoreFirstPerson = state == RE::CameraState::kFirstPerson || cachedFirstPerson || forLooting || improved;
        improvedCameraZoom.reset();
        if (improved) {
            improvedCameraZoom          = improved->targetZoomOffset;
            const float zoom            = improved->savedZoomOffset > IMPROVED_CAMERA_ZOOM ? improved->savedZoomOffset : 0.2f;
            improved->targetZoomOffset  = zoom;
            improved->currentZoomOffset = zoom;
        }
    }
    if (!ridingCamera && !furnitureBase && state < RE::CameraState::kThirdPerson) {
        camera->SetState(camera->cameraStates[RE::CameraState::kThirdPerson].get());
        camera->Update();
    }

    worldFOV = camera->worldFOV;

    // a rider's horse is animated with them in a paused menu
    const bool riding = subject->IsOnMount();
    mount = {};
    RE::NiPointer<RE::Actor> horse;
    if (riding && subject->GetMount(horse) && horse) {
        mount = horse->GetHandle();
    }

    // anyone the one shown is holding (carried, or riding behind them) is placed against them each frame by the mod doing the holding,
    // which a paused menu skips, so they're animated here as well, and kept where they are against the saddle or the holder's pelvis, so
    // they move with them. they're found by their 3D, as Cat Carry parks a held animal's actor behind you while posing its 3D in your
    // arms. that mod poses the animal and your arms round it itself, so neither is animated or moved here (see IsAnimatedHere)
    auto* horseModel = horse ? horse->Get3D(false) : nullptr;
    auto* subjectModel = subject->Get3D(false);
    RE::NiAVObject* carrier = horseModel ? horseModel->GetObjectByName("SaddleBone") : nullptr;
    if (!carrier && subjectModel) {
        carrier = subjectModel->GetObjectByName("NPC Pelvis [Pelv]");
    }
    held.clear();
    auto* processes = keepObstructions ? nullptr : RE::ProcessLists::GetSingleton();  // not round a merchant or victim, where it'd catch the player
    if (processes) {
        for (const auto& handle : processes->highActorHandles) {
            const auto actor = handle.get();
            auto* model = actor ? actor->Get3D(false) : nullptr;
            if (!model || actor.get() == subject || actor.get() == horse.get()) {
                continue;
            }

            const RE::NiPoint3 at = model->world.translate;
            const RE::NiPoint3 actorAt = actor->GetPosition();
            const bool posed = std::hypot(at.x - actorAt.x, at.y - actorAt.y) > HELD_REACH;
            const float reach = posed ? POSED_REACH : HELD_REACH;
            const auto closeTo = [&](const RE::NiPoint3& to) {
                return std::hypot(at.x - to.x, at.y - to.y) < reach && std::abs(at.z - to.z) < HELD_HEIGHT;
            };
            if (closeTo(subject->GetPosition()) || (horse && closeTo(horse->GetPosition()))) {
                Held one{ actor->GetHandle(), !posed };
                if (!posed && carrier) {
                    one.carriedBy = RE::NiPointer<RE::NiAVObject>(carrier);
                    one.offset = carrier->world.Invert() * model->world;
                }
                held.push_back(std::move(one));
            }
        }
    }
    const bool holding = !held.empty();

    // how the one shown meets the camera:
    // - they turn to face it: the player with Turn Character on
    // - it comes round to their front instead (looking down along them, lying down): with Turn Character off, and always when sitting,
    //   lying down, riding, or holding someone. turning them would take them off the seat or bed, and the game or a mod only brings a
    //   horse or whoever they hold round with them over a few frames, so it'd be seen catching up. a follower or whoever's given a gift
    //   too, left as they stand or sit
    // - looting, or on the move, it stays behind them, as turning them away from the chest looks wrong and the view should follow them.
    //   pickpocketing too, side on to the pair (AimAtMark), and never turned
    // - in a conversation the same, but a follower shown already faces the player, so the view comes from the player's side
    // - a merchant shown is seen from their front, or wherever's clear (AimAtMerchant), chest up and never turned
    // a stand-in pose (MenuPose) shows the player at rest, so looting's framed as any other menu
    const bool looting = menuName == RE::ContainerMenu::MENU_NAME && !shownFollower && !MenuPose::Active();
    const bool fromBehind = looting;
    const bool seated = sitting || lying;
    const bool talking = RE::UI::GetSingleton()->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
    auto* talkingTo = talking ? GetConversationPartner() : nullptr;
    partner = talkingTo && talkingTo != subject ? talkingTo->GetHandle() : RE::ActorHandle{};
    if (pausing) {
        for (const auto& one : held) {
            if (const auto actor = one.actor.get(); actor && actor.get() != player) {
                SettleFace(actor.get());
            }
        }
        if (const auto other = partner.get(); other && other.get() != player) {
            SettleFace(other.get());
        }
    }

    // whoever's shown in the player's place can be in a seat or bed of their own, so isn't turned by hand either
    const bool otherSeated   = shownOther && shownOther->AsActorState()->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal;
    const bool turnable      = !shownOther && !crafting && !riding && !holding;
    // opened over RaceMenu, it eases in from the view there, so the game's camera isn't moved out of the way first, or it'd start from that
    const bool overRaceMenu  = RE::UI::GetSingleton()->IsMenuOpen(RE::RaceSexMenu::MENU_NAME);
    const bool turnCharacter = turnable && Settings::values.turnCharacter && !fromBehind && !seated;
    const bool cameraToFront = !shownMerchant && !crafting && !moving && !fromBehind && (!turnCharacter || (talking && shownFollower));

    // a fresh camera for a front view, so it doesn't vary with how the player was looking, in a conversation, whose camera isn't the
    // game's, and on the move from first person, as the third-person camera just switched to is still easing out from the head. otherwise
    // the view carries on from the game's camera
    const bool freshBase = !shownMerchant && (cameraToFront || talking || (moving && fromFirstPerson));

    // a front view up against a wall (a shelf, a bookcase) comes round to a clear front corner instead, the camera's side first, aimed here
    // as the merchant's is. straight ahead stays FUCK's own front view. not lying down or on a dragon, whose views FUCK places itself
    const bool flying = riddenRace && riddenRace->data.flags.any(RE::RACE_DATA::Flag::kFlies);
    bool frontCorner = false;
    const float framingReach = FramingReach((gift && shownFollower) || (Settings::values.upperBody && !previewShowsPlayer));
    if (const auto chest = cameraToFront && !lying && !flying && !furnitureBase && !overRaceMenu ? ChestOf(subject) : std::nullopt) {
        auto* cameraRoot = camera->cameraRoot.get();
        const RE::NiPoint3 eye = cameraRoot ? cameraRoot->world.translate : player->GetPosition();
        const float facing = subject->GetAngleZ();
        const auto out = ClearFront(subject, *chest, facing, SideOf(*chest, facing, eye), framingReach, { subject, player, horse.get() });
        if (out && *out != facing) {
            AimCamera(camera, *chest, *out + RE::NI_PI, FRONT_PITCH, FRONT_BACK);
            frontCorner = true;
        }
    }

    // the player's look is levelled, so they don't hold their head looking up or down. not in a conversation, whose camera aims with it
    pitchLevelled = !talking;
    if (pitchLevelled) {
        player->data.angle.x = 0.1f;
        player->Update3DPosition(true);
    }

    // on horseback on the move, the view behind starts from the same place each time, rather than wherever the camera was aimed
    if (shownMerchant) {
        AimAtMerchant(shownMerchant, player, camera);
    }
    if (shownVictim) {
        AimAtMark(shownVictim, player, camera);
    }
    if (bench) {
        benchShiftScale   = PlaceBenchCamera(player, camera, *bench);
        benchShiftPlaced  = GetFrameShift();
        benchShiftPlacedY = Settings::values.frameShiftY;
        benchShift        = benchShiftPlaced;
        benchShiftY       = benchShiftPlacedY;
    }
    if (moving && horse) {
        MoveCameraBehindMount(horse.get(), subject, camera);
    }

    // a view carried on from the game's camera is turned clear of any wall behind where the framing will put it. the others are placed
    // above, or by FUCK, and a moving view stays behind
    const bool carriedOn = !shownMerchant && !shownVictim && !bench && !furnitureBase && !moving && !riding && !lying && !cameraToFront && !freshBase && !overRaceMenu;
    if (carriedOn) {
        AimClearOfWalls(subject, camera, framingReach, { subject, player, horse.get() });
    }

    // the game's field of view while they're shown, as a conversation camera can leave a narrow lens that frames them from far off.
    // Stop puts it back
    if (talking) {
        camera->worldFOV = GetDefaultWorldFOV(camera->worldFOV);
    }

    // FUCK's camera goes on last, once the camera above is ready. resumable, so another plugin's camera pauses it rather than ending it
    FUCK::CameraSessionOptions options;
    options.client = this;
    options.base = furnitureBase ? FUCK::CameraBase::kOffset : FUCK::CameraBase::kThirdPerson;
    options.subject = shownOther;
    // pickpocketing, the player's framed beside the mark
    if (shownVictim) {
        options.alsoFramed = player;
    }
    // No keyboard camera keys while the menu is using them. Physics and effects keep moving in a paused menu.
    using Flags = FUCK::CameraSessionFlags;
    options.flags = Flags::kResumable | Flags::kNoKeyboard | Flags::kRunPhysics | Flags::kRunEffects;
    // the one shown faces the camera, so their head would turn round to look where it looks
    options.flags |= Flags::kHoldHeadStill;
    if (!moving && turnCharacter) {
        options.flags |= FUCK::CameraSessionFlags::kFaceCamera;
    }
    // opens on a conversation camera's view, so the handover doesn't jump, and on the game's while a looting animation's script held it,
    // or RaceMenu's
    if (talking || easeIn || overRaceMenu) {
        options.flags |= FUCK::CameraSessionFlags::kStartFromView;
    }
    // whatever Turn Character says, as the view behind is only for while they're moving
    turnOnStop = moving && turnable && !fromBehind && !seated;
    stoppedFor = 0.0f;
    if (cameraToFront && !frontCorner && !furnitureBase) {
        options.flags |= FUCK::CameraSessionFlags::kCameraToFront;
    }
    if (freshBase && !frontCorner && !furnitureBase) {
        options.flags |= FUCK::CameraSessionFlags::kFreshBase;
    }

    // no turning from behind, on a seat, in a bed, on a horse, holding someone, or a merchant, where it would look wrong
    if (fromBehind || seated || otherSeated || riding || holding || shownMerchant || crafting) {
        options.flags |= FUCK::CameraSessionFlags::kNoTurning;
    }

    // opens where the camera was left last time, otherwise from the default framing. not on the move, as that view is from behind and the
    // remembered one is from the front, nor with anyone else shown, in containers, on a horse, seated, or in a conversation, as a
    // remembered angle wouldn't suit the spot, nor for Apparel Preview, which frames the whole body
    remembering = Settings::values.rememberCamera && !moving && !mounted && !seated && !talking && !shownOther && !previewShowsPlayer &&
                  !crafting && !container;
    // and how they were turned, which wins over turning them to face the camera. not holding someone, who'd be seen catching up
    rememberingFacing = remembering && Settings::values.rememberFacing && !holding;
    keptView.reset();
    if (remembering) {
        options.flags |= FUCK::CameraSessionFlags::kRememberCamera;
    }
    if (rememberingFacing) {
        options.flags |= FUCK::CameraSessionFlags::kRememberFacing;
    }

    // the obstruction hiding goes by the same part of the body. not on a dragon, whose framing already shows the rider with some of it.
    // a merchant always, as across a counter they're seen from the chest up, and whoever's given a gift, face to face in a conversation,
    // and a desk's alchemy lab or enchanter. never the player shown
    // for Apparel Preview, so the piece is seen whole, nor at other benches
    const bool onDragon = riddenRace && riddenRace->data.flags.any(RE::RACE_DATA::Flag::kFlies);
    upperBodyForced  = shownMerchant || (gift && shownFollower) || (bench && bench->desk);
    upperBodyAllowed = !onDragon && !previewShowsPlayer && !crafting;
    spellView        = Settings::values.previewSpell && menuName == RE::MagicMenu::MENU_NAME;
    handsReadied     = IsReadiedNow();
    readiedChangeFor = 0.0f;
    // opened straight into, framed for it at once
    spellFramed      = spellView && upperBodyAllowed && !handsReadied;
    spellReadied     = spellView && upperBodyAllowed && handsReadied;
    const bool upperBody = upperBodyForced || ((Settings::values.upperBody || spellView) && upperBodyAllowed);
    upperBodyFramed  = upperBody;
    if (upperBody) {
        options.flags |= FUCK::CameraSessionFlags::kFrameUpperBody;
    }

    // an animation can kneel the player at a chest, settle them into a seat or bed, or stand them up from petting a dog as the menu opens,
    // so the framing follows on foot too. framed from the chest up, it follows drawing a weapon or crouching, as idle sway doesn't change
    // the upper body's measure. not riding or on the move, whose views FUCK places from behind, nor at a crafting station but a desk,
    // framed by its own view, where the work's animation (shovelling at a smelter) would have the camera bob along with it
    if (upperBody || (!crafting && (looting || seated || (!riding && !moving)))) {
        options.flags |= FUCK::CameraSessionFlags::kFollowPose;
    }

    // what stands between the camera and the one shown is hidden, though nothing round a merchant, a victim or a bench
    if (Settings::values.hideObstructions && !keepObstructions) {
        options.flags |= FUCK::CameraSessionFlags::kHideObstructions;
    }
    if (holding) {
        options.framingMargin = HOLDING_MARGIN;
    }
    if (bench && bench->desk) {
        options.framingMargin = CLOSE_WORK_MARGIN;
    }
    framingMargin = options.framingMargin;
    // framed from the start unless a bench's own view is placed, so it's what a reset goes back to
    options.startFramed = !bench || !bench->shot;
    bookPan             = readingBook ? 1.0f : 0.0f;  // starting with a book open, as one read in the world, framed for it at once
    options.framingRect = GetFraming(GetListEdge(), benchFraming);
    if (options.startFramed) {
        options.startFov  = Settings::values.startFov;
        options.startTilt = GetTilt();
    }

    if (!FUCK::BeginCameraSession(options)) {
        logger::warn("[MenuCamera] FUCK's camera wouldn't start.");
        active = true;  // let Stop undo the setup above
        Stop();
        return;
    }

    active = true;
    ApplyAnimation();
    ItemDisplay::UpdateBook();

    // opened straight into the spell preview over a remembered view, which it takes over from as a switch to it would, the subject
    // turned at once rather than seen turning
    if (remembering && spellView) {
        spellView = false;
        ApplySpellView(true);
        FUCK::SetCameraSubjectYaw(this, 0.0f, false);
    }

    // defer the tutorial until the initial framing updates finish
    tutorialPending = !Settings::values.tutorialSeen;
    tutorialFrames = 0;
}

void MenuCamera::RetryContainerStart()
{
    if (!retryContainer) {
        return;
    }
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* controls = RE::PlayerControls::GetSingleton();
    if (!player || (controls && controls->data.povScriptMode)) {
        return;
    }
    const auto pose = player->AsActorState()->GetSitSleepState();
    if (pose != RE::SIT_SLEEP_STATE::kNormal && pose != RE::SIT_SLEEP_STATE::kIsSitting && pose != RE::SIT_SLEEP_STATE::kIsSleeping) {
        return;
    }
    retryContainer = false;
    retried = true;  // eases in from the game's view, which it's shown since the container opened
    EventProcessor::GetSingleton()->ApplyLiveSettings();
}

void MenuCamera::RestorePerspective()
{
    if (!std::exchange(restoreFirstPerson, false)) {
        return;
    }
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* camera = RE::PlayerCamera::GetSingleton();
    const auto state = camera && camera->currentState ? camera->currentState->id : RE::CameraState::kTotal;
    if (!player || state == RE::CameraState::kTotal || player->IsOnMount() || state == RE::CameraState::kMount ||
        state == RE::CameraState::kDragon) {
        improvedCameraZoom.reset();
        return;
    }
    if (GetWorkbench(player)) {
        firstPersonAfterBench = true;
    } else if (state == RE::CameraState::kThirdPerson || state == RE::CameraState::kTween) {
        EnterFirstPerson(camera);
    } else {
        improvedCameraZoom.reset();
    }
}

// the game's first person, or Improved Camera's, by zooming its third-person camera back into the head
void MenuCamera::EnterFirstPerson(RE::PlayerCamera* camera)
{
    const auto zoom = std::exchange(improvedCameraZoom, std::nullopt);
    auto*      state = camera->currentState.get();
    if (!zoom) {
        camera->ForceFirstPerson();
    } else if (state && state->id == RE::CameraState::kThirdPerson) {
        auto* third              = static_cast<RE::ThirdPersonState*>(state);
        third->targetZoomOffset  = *zoom;
        third->currentZoomOffset = *zoom;
    }
}

void MenuCamera::Stop()
{
    retryContainer = false;
    if (!active) {
        return;
    }

    // the view the spell preview took over from, put back at once so it's the one remembered
    if (keptView && HasCamera()) {
        FUCK::SetCameraView(this, *keptView, false);
    }
    keptView.reset();
    remembering       = false;
    rememberingFacing = false;

    active = false;
    MenuPose::End();
    tutorialPending = false;
    tutorialFrames = 0;
    SettingsUI::HideControls();
    ItemDisplay::UpdateBook();
    mouseOnList = false;
    SetFrozen(false);

    // FUCK's camera comes off first, then everything Start changed goes back
    SpellHand::Clear(this);
    FUCK::EndCameraSession(this);
    RemoveShade();
    ShowPlayer();

    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* camera = RE::PlayerCamera::GetSingleton();

    // back in first person the view is their heading, so it comes back as the third-person camera would: still walking, the way the
    // menu's view looked (FUCK leaves the game camera looking that way), so the direction held carries on, otherwise as before the menu
    std::optional<float> firstPersonYaw;
    if (restoreFirstPerson && !restarting) {
        const auto* controls = RE::PlayerControls::GetSingleton();
        const bool  moving   = controls && controls->data.moveInputVec.Length() >= 0.01f;
        const auto* state    = camera->currentState.get();
        if (moving && state && state->id == RE::CameraState::kThirdPerson) {
            firstPersonYaw = player->GetAngleZ() + static_cast<const RE::ThirdPersonState*>(state)->freeRotation.x;
        } else {
            firstPersonYaw = playerAngleZ;
        }
    }

    // not between the merchant and the player on a restart, which goes straight back to third person, nor from the furniture camera,
    // which was never left
    if (!restarting) {
        RestorePerspective();
    }
    furnitureBase = false;
    benchPlaced = false;
    benchShiftScale = 0.0f;
    if (!restarting) {
        previewShowsPlayer = false;
        previewOffFor      = 0.0f;
        ApplyItemHiding();
    }

    // FUCK turns the one shown to face the camera, by their heading or their 3D, so this puts them back to how they were facing
    auto* subject = GetSubject();
    RestoreFace(subject);
    if (subject != player) {
        subject->data.angle.z = followerAngleZ;
        subject->Update3DPosition(true);
    }
    follower = {};
    merchantShown    = false;
    hidingPlayer     = false;

    mount = {};

    // anyone held goes back to where the game has them, for the mod holding them to place again
    for (const auto& one : held) {
        if (const auto actor = one.actor.get()) {
            actor->Update3DPosition(true);
        }
    }
    held.clear();
    partner = {};

    // their look only if it was levelled, as a conversation camera aims with it
    if (pitchLevelled) {
        player->data.angle.x = playerAngleX;
    }
    player->data.angle.z = firstPersonYaw.value_or(endAngleZ);

    camera->worldFOV = worldFOV;
    camera->Update();
    player->Update3DPosition(true);
}

void MenuCamera::Update(float interval)
{
    if (!active) {
        return;
    }

    // once a frame, as the menu switched over from (inventory to magic) can still be advancing with the one switched to, each running
    // this, which doubled the camera's moves. a second call that soon after the first is the same frame
    constexpr auto SAME_FRAME = std::chrono::microseconds(500);
    const auto     now        = std::chrono::steady_clock::now();
    if (now - lastUpdate < SAME_FRAME) {
        return;
    }
    lastUpdate = now;

    // the game times its menus in whole milliseconds, so at a high frame rate the steps are uneven. averaged, they're even and still add up
    // to the same time
    constexpr float AVERAGE_RATE = 0.1f;
    constexpr float MAX_STEP     = 0.1f;
    static float    step         = 1.0f / 60.0f;
    if (interval > 0.0f) {
        step     = std::lerp(step, std::min(interval, MAX_STEP), AVERAGE_RATE);
        interval = step;
    }

    // shownMenu stays the inventory when it switches over to magic, as the two share a view
    constexpr float READIED_SETTLE = 0.5f;  // seconds
    readiedChangeFor = IsReadiedNow() == handsReadied ? 0.0f : readiedChangeFor + interval;
    if (readiedChangeFor >= READIED_SETTLE) {
        handsReadied     = !handsReadied;
        readiedChangeFor = 0.0f;
    }

    // and not under Fitting Room's outfit editor, which shows the player in what they'd wear
    const bool spells = Settings::values.previewSpell && RE::UI::GetSingleton()->IsMenuOpen(RE::MagicMenu::MENU_NAME) &&
                        !EventProcessor::GetSingleton()->IsFittingRoomOpen();
    SpellHand::Update(this, spells, handsReadied, interval);
    ApplySpellView(spells);
    UpdateSpellHiding();

    if (FollowApparelPreview(interval)) {
        return;
    }

    const bool paused = RE::UI::GetSingleton()->GameIsPaused();

    // turning them to face the camera, or the player turning them, is undone as the menu closes, but where they walked to is kept
    const auto* controls = RE::PlayerControls::GetSingleton();
    if (!paused && controls && controls->data.moveInputVec.Length() >= 0.01f) {
        endAngleZ = RE::PlayerCharacter::GetSingleton()->GetAngleZ();
    }

    // The view stays behind someone moving as the menu opens. In an unpaused menu, turn them to face it once they stop.
    if (turnOnStop && (!Settings::values.turnOnStop || paused)) {
        stoppedFor = 0.0f;
    } else if (turnOnStop) {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* process = player->GetActorRuntimeData().currentProcess;
        const float speed = process && process->middleHigh ? process->middleHigh->currentMovementSpeed : 0.0f;
        stoppedFor = speed > MOVING_SPEED ? 0.0f : stoppedFor + interval;
        if (stoppedFor >= TURN_AFTER && FUCK::FaceCameraSubject(this, true)) {
            turnOnStop = false;
        }
    }

    // FUCK-RACE's cap, so one long frame can't skip the idle ahead
    interval = std::min(interval, 0.1f);

    // a book opened or put away eases the framing over for it, framed afresh each step
    constexpr float BOOK_PAN_TIME = 0.4f;  // seconds
    if (const float to = readingBook ? 1.0f : 0.0f; bookPan != to) {
        bookPan = to > bookPan ? std::min(bookPan + interval / BOOK_PAN_TIME, to) : std::max(bookPan - interval / BOOK_PAN_TIME, to);
        ApplyFraming();
    }

    // a paused world skips the animation and scene update of the one shown, their horse, and anyone they hold, so it's done here (see
    // IsAnimatedHere for who's left out). with skyrim souls the game runs it itself. the horse first, as the rider sits on it
    const auto shown = GetShown();
    if (!playerFrozen && paused) {
        for (auto* actor : shown) {
            if (!IsAnimatedHere(actor)) {
                continue;
            }

            actor->UpdateAnimation(interval);
            if (auto* root = actor->Get3D(false)) {
                RE::NiUpdateData data{};
                root->Update(data);
            }
        }

        // anyone held moves with what carries them, now it's moved this frame
        for (const auto& one : held) {
            const auto actor = one.actor.get();
            auto* root = actor ? actor->Get3D(false) : nullptr;
            if (!root || !one.carriedBy) {
                continue;
            }
            const RE::NiTransform at = one.carriedBy->world * one.offset;
            root->local = root->parent ? root->parent->world.Invert() * at : at;
            RE::NiUpdateData data{};
            root->Update(data);
        }

        // and who they're talking to, as across a counter they're in view too
        if (const auto other = partner.get(); other && std::ranges::find(shown, other.get()) == shown.end()) {
            other->UpdateAnimation(interval);
            if (auto* root = other->Get3D(false)) {
                RE::NiUpdateData data{};
                root->Update(data);
            }
        }
    }

    MenuPose::Hold();

    // after the menu, so the camera frames this frame's pose. with skyrim souls FUCK also keeps it on top of the game's own camera
    FUCK::UpdateCamera(this, interval);

    // let the native menu entrance animation finish before the controls overlay appears
    if (tutorialPending && HasCamera() && ++tutorialFrames >= 12) {
        tutorialPending = false;
        SettingsUI::ShowControls();
    }

    // a hidden player is hidden again once the camera's placed, in case anything shows them
    if (hidingPlayer) {
        HidePlayer();
    }

    UpdateShade(interval);
}

// freezes or thaws the one shown to match the setting, while a menu is open
void MenuCamera::ApplyAnimation()
{
    SetFrozen(active && !Settings::values.animateCharacter);
}

// everyone in view as part of the one shown: their horse, then them, then anyone they hold
std::vector<RE::Actor*> MenuCamera::GetShown() const
{
    std::vector<RE::Actor*> shown;
    if (const auto horse = mount.get()) {
        shown.push_back(horse.get());
    }
    shown.push_back(GetSubject());
    for (const auto& one : held) {
        if (const auto actor = one.actor.get()) {
            shown.push_back(actor.get());
        }
    }
    return shown;
}

// in barter, the player is shown in the merchant's place while Apparel Preview has a piece on them, to see it, and the merchant again once
// nothing's been previewed for a moment, so passing over rows that can't be previewed doesn't swap back and forth. true if it restarted
bool MenuCamera::FollowApparelPreview(float interval)
{
    constexpr float BACK_AFTER = 1.0f;  // seconds without a preview before the merchant's shown again

    if (shownMenu != RE::BarterMenu::MENU_NAME || (!merchantShown && !previewShowsPlayer)) {
        return false;
    }

    const bool previewing = IsApparelPreviewing();
    if (previewing && merchantShown) {
        previewShowsPlayer = true;
        previewOffFor = 0.0f;
        Restart(shownMenu);
        ApplyItemHiding();
        return true;
    }

    previewOffFor = previewing ? 0.0f : previewOffFor + interval;
    if (previewShowsPlayer && previewOffFor >= BACK_AFTER) {
        previewShowsPlayer = false;
        ApplyItemHiding();
        Restart(shownMenu);
        return true;
    }

    // each frame, as the setting can change
    if (previewShowsPlayer) {
        ApplyItemHiding();
    }
    return false;
}

// the card and 3D item as the settings hide them in each menu, both while Apparel Preview has a piece on the player, if that's set, and the
// magic menu's 3D spell where the spell preview hides it
void MenuCamera::ApplyItemHiding()
{
    using FUCK::ItemMenus;
    const auto& values = Settings::values;
    const auto  menus  = [&values](bool items, bool magic) {
        auto hidden = ItemMenus::kNone;
        if (values.enabled) {
            hidden |= items ? ItemMenus::kItems : ItemMenus::kNone;
            hidden |= magic ? ItemMenus::kMagic : ItemMenus::kNone;
        }
        return hidden;
    };
    auto preview = menus(values.hidePreviewItems, values.hidePreviewMagic);
    auto card    = menus(values.hideCardItems, values.hideCardMagic);
    if (previewShowsPlayer && HideApparelPreviewItems()) {
        preview |= ItemMenus::kItems;
        card    |= ItemMenus::kItems;
    }
    spellPreviewHidden = HidesSpellPreview();
    if (spellPreviewHidden) {
        preview |= ItemMenus::kMagic;
    }
    FUCK::SetItemDisplayHidden(preview, card);
}

// too narrow for the magic menu's 3D spell beside the player holding theirs up, so it can be hidden, for the settings panel
bool MenuCamera::IsNarrowScreen()
{
    return IsNarrow();
}

// the 3D spell's hiding again as what it goes by changes, the screen's shape and Fitting Room included, from the camera's updates and the
// settings panel
void MenuCamera::UpdateSpellHiding()
{
    if (HidesSpellPreview() == spellPreviewHidden) {
        return;
    }
    ApplyItemHiding();
    // let go of as one's hovered with nothing held, whose 3D the menu asked for while still hidden, so it's asked for again
    auto* ui   = RE::UI::GetSingleton();
    auto  menu = !spellPreviewHidden && ui ? ui->GetMenu<RE::MagicMenu>() : nullptr;
    if (auto* movie = menu ? menu->uiMovie.get() : nullptr) {
        RE::GFxValue args[2];
        args[0] = "UpdateItem3D";
        movie->CreateArray(&args[1]);
        RE::GFxValue yes{ true };
        args[1].PushBack(yes);
        movie->Invoke("_global.gfx.io.GameDelegate.call", nullptr, args, 2);
    }
}

// shows someone else in the same menu: everything goes back, then is set up again, staying in third person between. the first-person cache
// holds still, as putting the camera back would otherwise record third person in it
void MenuCamera::Restart(std::string menuName)
{
    const bool wasCacheFrozen = cacheFrozen;
    cacheFrozen = true;
    restarting = true;
    Stop();
    Start(menuName);
    restarting = false;
    cacheFrozen = wasCacheFrozen;

    // if it can't start again (combat began), first person comes back as a close would
    if (!active) {
        RestorePerspective();
    }
}

// the menu's edges darken while the player sneaks unseen and clear as they're noticed, so it shows whether a theft would be seen. not in
// barter or a follower's inventory. a paused menu keeps how it was as it opened, as nobody can notice them till it closes
void MenuCamera::UpdateShade(float interval)
{
    constexpr float EASE  = 0.4f;   // seconds to darken or clear
    constexpr float CHECK = 0.25f;  // seconds between detection checks

    auto* player = RE::PlayerCharacter::GetSingleton();
    const bool sneaking = shadeAllowed && Settings::values.sneakVignette && !SneakEyeDisabled() && player->IsSneaking();
    if (sneaking) {
        shadeCheckIn -= interval;
        if (shadeCheckIn <= 0.0f) {
            shadeCheckIn = CHECK;
            unseen = IsUnseen(player);
        }
    }

    const float target = sneaking && unseen ? 1.0f : 0.0f;
    const float step = interval / EASE;
    shade = target > shade ? std::min(target, shade + step) : std::max(target, shade - step);

    const auto view = RE::UI::GetSingleton()->GetMovieView(shownMenu);
    if (!view) {
        return;
    }

    RE::GFxValue clip;
    if (!view->GetVariable(&clip, SHADE_PATH) || !clip.IsDisplayObject()) {
        if (shade <= 0.0f) {
            return;
        }
        CreateShade(view.get());
        if (!view->GetVariable(&clip, SHADE_PATH) || !clip.IsDisplayObject()) {
            return;
        }
    }

    RE::GFxValue::DisplayInfo info;
    clip.GetDisplayInfo(&info);
    info.SetAlpha(shade * 100.0);
    clip.SetDisplayInfo(info);
}

void MenuCamera::RemoveShade()
{
    shade = 0.0f;
    shadeCheckIn = 0.0f;
    unseen = false;
    const auto view = RE::UI::GetSingleton()->GetMovieView(shownMenu);
    RE::GFxValue clip;
    if (view && view->GetVariable(&clip, SHADE_PATH) && clip.IsDisplayObject()) {
        clip.Invoke("removeMovieClip");
    }
}

// the player out of the way of whoever's shown in front of them, by each part under their own 3D (not first person's), as outdoors the
// game shows the 3D itself again every frame. only parts that were drawn, so only those are put back
void MenuCamera::HidePlayer()
{
    auto* model = RE::PlayerCharacter::GetSingleton()->Get3D(false);
    auto* node = model ? model->AsNode() : nullptr;
    if (!node) {
        return;
    }
    for (auto& part : node->GetChildren()) {
        if (part && !part->GetAppCulled()) {
            part->SetAppCulled(true);
            // something can show one again each frame, and it's only listed once
            if (std::ranges::find(hiddenParts, part) == hiddenParts.end()) {
                hiddenParts.emplace_back(part);
            }
        }
    }
}

void MenuCamera::ShowPlayer()
{
    for (auto& part : hiddenParts) {
        if (part) {
            part->SetAppCulled(false);
        }
    }
    hiddenParts.clear();
}

// whether this frame's animation is run here for someone shown: not for a mannequin, held in its pose, nor a held animal another mod poses
// itself, nor for the one holding it, as that mod poses their arms round it too
bool MenuCamera::IsAnimatedHere(RE::Actor* actor) const
{
    if (Settings::IsManakin(actor)) {
        return false;
    }

    const auto posedBy = [&](const Held& one) { return !one.animated && (actor == GetSubject() || one.actor.get().get() == actor); };
    return std::ranges::none_of(held, posedBy);
}

// FUCK holds the one shown still whether or not the game is paused (skyrim souls), eyes open
void MenuCamera::SetFrozen(bool freeze)
{
    if (freeze != playerFrozen) {
        FUCK::SetActorFrozen(GetSubject(), freeze);
        playerFrozen = freeze;
    }
}

// the body framed afresh, after the frame shifts change. a hand-set bench view is slid across by the changes instead, through
// FUCK's offsets, so any move of the user's is kept
void MenuCamera::ApplyFraming()
{
    if (!HasCamera()) {
        return;
    }
    ApplyUpperBody();
    if (!benchPlaced) {
        if (FUCK::IsCameraBodyFramed(this)) {
            FUCK::SetCameraBodyFraming(this, true, GetFraming(GetListEdge(), benchFraming), framingMargin);
        }
        return;
    }

    const float shift  = GetFrameShift();
    const float shiftY = Settings::values.frameShiftY;
    FUCK::CameraOffsets offsets;
    if (benchShiftScale > 0.0f && (shift != benchShift || shiftY != benchShiftY) && FUCK::GetCameraOffsets(this, offsets)) {
        offsets.translate.x -= (shift - benchShift) * benchShiftScale;
        offsets.translate.z -= (shiftY - benchShiftY) * benchShiftScale;
        FUCK::SetCameraOffsets(this, offsets);
        benchShift  = shift;
        benchShiftY = shiftY;
    }
}

// a book opened or was put away, which the framing eases over for (Update)
void MenuCamera::SetReadingBook(bool reading)
{
    readingBook = reading;
}

// the Starting FOV or Tilt Offset changed while shown, so a framed view moves to them, and a reset or newly framed item goes back to
// them. a bench view placed by hand opened at the game's FOV, level, which stays
void MenuCamera::ApplyStartView()
{
    if (HasCamera() && !benchPlaced) {
        FUCK::CameraStartView view;
        view.fov  = Settings::values.startFov;
        view.tilt = GetTilt();
        FUCK::SetCameraStartView(this, view);
    }
}

// the Upper Body setting changed while shown, so it's framed again in place, unless it's forced or can't apply here
void MenuCamera::ApplyUpperBody()
{
    if (!HasCamera()) {
        return;
    }
    const bool upper = upperBodyForced || ((Settings::values.upperBody || spellView) && upperBodyAllowed);
    if (upper != upperBodyFramed) {
        FUCK::SetCameraUpperBody(this, upper);
        upperBodyFramed = upper;
    }
}

// in the magic menu, framed from the waist up, and with hands down further right (GetFraming), so the spell held up is in view, as
// SpellHand turns them a little towards it. readied, they're framed as they stand
void MenuCamera::ApplySpellView(bool magic)
{
    // changed with SpellHand's turn and raised arms, which FUCK's pose-following then leaves be as they ease
    const bool framed   = magic && upperBodyAllowed && !handsReadied;
    const bool switched = magic != spellView;
    const bool reframed = framed != spellFramed;
    spellView           = magic;
    spellFramed         = framed;
    spellReadied        = magic && upperBodyAllowed && handsReadied;
    if (!switched && !reframed) {
        ApplyUpperBody();
        return;
    }

    // with Remember Camera, the view going into the spell preview is kept aside first, and going out it's eased back to, into the
    // framing as the settings have it now, the subject turned back as they were with Remember Facing, else to face the camera
    if (FUCK::CameraView kept; switched && magic && remembering && FUCK::GetCameraView(this, kept)) {
        kept.hasFacing = kept.hasFacing && rememberingFacing;
        keptView       = kept;
    }
    if (switched && !magic && keptView) {
        FUCK::SetCameraView(this, *keptView);
        if (!keptView->hasFacing) {
            FUCK::SetCameraSubjectYaw(this, 0.0f);
        }
        keptView.reset();
        ApplyFraming();
        return;
    }

    // the spell's framing is its own, so going in or out of it (the inventory and magic menus switched, Fitting Room over the magic menu,
    // a weapon drawn or put away in it) frames afresh, eased over from where it is, without the moves made for the last, and a menu
    // switched to turns the subject back to face the camera, which the spell's turn is from. where the camera's going, without the
    // moves, rather than where it is
    ApplyFraming();
    FUCK::CameraOffsets offsets;
    if (HasCamera() && !benchPlaced && FUCK::GetCameraOffsets(this, offsets)) {
        offsets.translate = {};
        offsets.orbit     = 0.0f;
        offsets.pitch     = 0.0f;
        offsets.roll      = 0.0f;
        FUCK::SetCameraOffsets(this, offsets);
    }
    if (switched) {
        FUCK::SetCameraSubjectYaw(this, 0.0f);
    }
}

// back to the starting framing, swooping there from where the camera is
void MenuCamera::ResetCamera()
{
    if (!HasCamera()) {
        return;
    }

    FUCK::ResetCamera(this);
    if (!benchPlaced) {
        FUCK::SetCameraBodyFraming(this, true, GetFraming(GetListEdge(), benchFraming), framingMargin);
        return;
    }

    // a hand-set bench view's back where it was placed, then slid by any changes to the frame shifts since
    benchShift  = benchShiftPlaced;
    benchShiftY = benchShiftPlacedY;
    ApplyFraming();
}

void MenuCamera::OnCameraUpdate(FUCK::CameraControlState& state, float)
{
    // prompts take the input, so the camera waits for them
    state.inputAllowed = !IsPromptOpen();

    // FUCK's own menu is driven by the controller while it's open
    state.gamepadBlocked = FUCK::IsMenuOpen();

    // off, only the settings' sliders move the camera, and turning stays
    state.cameraMoves = Settings::values.cameraControls;

    // a press on the item list is the list's, so it doesn't turn or move anything. decided as the buttons go down, and kept while they're held
    const bool buttonsDown = FUCK::IsInputDown(FUCK::Keys::kMouse_Right) || FUCK::IsInputDown(FUCK::Keys::kMouse_Middle);
    if (!buttonsDown) {
        mouseOnList = IsCursorOverList();
    }
    state.mouseLocked = mouseOnList;
}

void MenuCamera::OnCameraTakenOver()
{
    logger::info("[MenuCamera] Another plugin took the camera.");
}