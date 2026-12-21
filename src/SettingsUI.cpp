#include "SettingsUI.h"
#include "EventProcessor.h"
#include "ItemDisplay.h"
#include "MenuCamera.h"
#include "Settings.h"

#include "API/IconsFontAwesome6.h"

namespace
{
    constexpr float POPUP_WIDTH = 560.0f;

    constexpr std::uint32_t LEFT_CTRL = std::to_underlying(RE::BSWin32KeyboardDevice::Key::kLeftControl);
    constexpr std::uint32_t LEFT_SHIFT = std::to_underlying(RE::BSWin32KeyboardDevice::Key::kLeftShift);
    // the menus have no keyboard camera controls, so FUCK's help leaves them out
    constexpr auto HELP_FLAGS = FUCK::CameraSessionFlags::kNoKeyboard;

    constexpr std::array<std::uint32_t, 5> CLOSE_KEYS{
        std::to_underlying(RE::BSWin32KeyboardDevice::Key::kEscape),
        std::to_underlying(RE::BSWin32KeyboardDevice::Key::kEnter),
        std::to_underlying(RE::BSWin32KeyboardDevice::Key::kTab),
        FUCK::Keys::kGP_A,
        FUCK::Keys::kGP_B};

    bool BeginCheckboxes(const char* id)
    {
        return FUCK::BeginTable(id, 2, FUCK::TableFlags::kSizingStretchSame);
    }

    bool Checkbox(const char* label, bool& setting, const char* help)
    {
        const bool changed = FUCK::Checkbox(label, &setting);
        if (changed) {
            Settings::Save();
        }

        FUCK::SetTooltip(help);
        return changed;
    }

    struct Icon
    {
        ImTextureID texture = 0;
        ImVec2 size{};
        const char* name = "";
    };

    Icon KeyIcon(std::uint32_t key)
    {
        Icon icon;
        icon.texture = FUCK::GetIconForKey(key, &icon.size);
        if (!icon.texture) {
            icon.name = FUCK::GetKeyName(key);
        }

        return icon;
    }

    void DrawIcon(const Icon& icon)
    {
        if (!icon.texture) {
            FUCK::AlignTextToFramePadding();
            FUCK::TextUnformatted(icon.name);
            return;
        }

        FUCK::DrawImage(icon.texture, icon.size);
    }

    // the icons with a plus between each, the plus centred on the icons' height
    void Row(const char* action, std::initializer_list<Icon> icons)
    {
        FUCK::LeftLabel(action);

        float height = 0.0f;
        for (const auto& icon : icons) {
            height = std::max(height, icon.size.y);
        }

        const float top = FUCK::GetCursorPos().y;
        const float plusY = top + std::max(0.0f, (height - FUCK::GetTextLineHeight()) * 0.5f);
        for (const auto& icon : icons) {
            if (&icon != icons.begin()) {
                FUCK::SameLine();
                FUCK::SetCursorPosY(plusY);
                FUCK::TextDisabled("%s", ICON_FA_PLUS);
                FUCK::SameLine();
                FUCK::SetCursorPosY(top);
            }

            DrawIcon(icon);
        }
    }

    // FUCK-RACE's window pattern
    class ControlsWindow final : public FUCK::IWindow, public REX::Singleton<ControlsWindow>
    {
    public:
        const char* Id() const override
        {
            return "Controls";
        }

        const char* Title() const override
        {
            return "$SPII_Title"_T;
        }

        void Draw() override
        {
            const bool appearing = FUCK::IsWindowAppearing();

            const ImVec2 size = FUCK::GetWindowSize();
            const ImVec2 pos = FUCK::GetWindowPos();

            // the active theme's window background with higher opacity, so the scene behind doesn't wash out the text
            ImVec4 bg = FUCK::GetStyleColorVec4(ImGuiCol_WindowBg);
            bg.w = std::max(bg.w, 0.94f);
            const ImVec2 bgMin(std::floor(pos.x), std::floor(pos.y));
            const ImVec2 bgMax(std::floor(pos.x + size.x), std::floor(pos.y + size.y));
            FUCK::DrawThemedRectFilled(bgMin, bgMax, bg, FUCK::GetStyleVar(ImGuiStyleVar_WindowRounding));

            // the padding, from where the content starts, to measure the size the window fits itself to
            const ImVec2 start = FUCK::GetCursorScreenPos();
            const ImVec2 padding(start.x - pos.x, start.y - pos.y);

            const bool gamepad = FUCK::GetInputDevice() == FUCK::InputDevice::kGamepad;
            const Icon dragIcon = KeyIcon(FUCK::Keys::kIcon_MouseMove);
            const Icon wheelIcon = KeyIcon(FUCK::Keys::kIcon_Wheel);

            FUCK::Dummy(ImVec2(FUCK::Scale(POPUP_WIDTH), 0.0f));
            FUCK::PushFontScaled(FUCK::GetFont(FUCK::Font::kLarge), 1.0f);
            FUCK::CenteredText("$SPII_ControlsTitle"_T);
            FUCK::PopFont();
            FUCK::Separator();

            // with camera controls off only turning is left
            const bool moves = Settings::values.cameraControls;

            if (FUCK::BeginTabBar("Controls")) {
                if (FUCK::BeginTabItem(FUCK::IconText(ICON_FA_COMPUTER_MOUSE, "$SPII_TabKBM"_T), appearing && !gamepad ? ImGuiTabItemFlags_SetSelected : 0)) {
                    Row("$SPII_Turn"_T, { KeyIcon(FUCK::Keys::kMouse_Right), dragIcon });
                    if (moves) {
                        Row("$SPII_Move"_T, { KeyIcon(FUCK::Keys::kMouse_Middle), dragIcon });
                        Row("$SPII_Tilt"_T, { KeyIcon(LEFT_CTRL), KeyIcon(FUCK::Keys::kMouse_Middle), dragIcon });
                        Row("$SPII_Zoom"_T, { KeyIcon(LEFT_CTRL), wheelIcon });
                        Row("$SPII_FOV"_T, { KeyIcon(LEFT_CTRL), KeyIcon(LEFT_SHIFT), wheelIcon });
                    }
                    Row("$SPII_ResetDoubleClick"_T, { KeyIcon(FUCK::Keys::kMouse_Middle) });
                    FUCK::EndTabItem();
                }

                if (FUCK::BeginTabItem(FUCK::IconText(ICON_FA_GAMEPAD, "$SPII_TabGamepad"_T), appearing && gamepad ? ImGuiTabItemFlags_SetSelected : 0)) {
                    const Icon hold = KeyIcon(FUCK::Keys::kGP_RB);
                    Row("$SPII_Turn"_T, { hold, KeyIcon(FUCK::Keys::kGP_X), KeyIcon(FUCK::Keys::kGP_Y) });
                    if (moves) {
                        Row("$SPII_Move"_T, { hold, KeyIcon(FUCK::Keys::kGP_LSX) });
                        Row("$SPII_OrbitZoom"_T, { hold, KeyIcon(FUCK::Keys::kGP_RSX) });
                        Row("$SPII_FOV"_T, { hold, KeyIcon(FUCK::Keys::kIcon_Triggers) });
                    }
                    Row("$SPII_Reset"_T, { hold, KeyIcon(FUCK::Keys::kGP_R3) });
                    FUCK::EndTabItem();
                }

                FUCK::EndTabBar();
            }

            // the rest of FUCK's camera controls, orbit, roll and the rest
            if (moves) {
                FUCK::LeftLabel("$SPII_MoreControls"_T);
                FUCK::DrawCameraHelpMarker(HELP_FLAGS);
            }

            FUCK::Dummy(ImVec2(0.0f, FUCK::Scale(14.0f)));

            const char* ok = "$SPII_Confirm"_T;
            const float width = FUCK::CalcTextSize(ok).x + FUCK::GetStyleVarVec(ImGuiStyleVar_FramePadding).x * 2.0f;
            FUCK::SetCursorPosX((size.x - width) * 0.5f);
            if (FUCK::Button(ok)) {
                SetOpen(false);
            }

            FUCK::SetItemDefaultFocus();

            // the content's size with the padding round it, as ImGui fits the window to next frame. measured on the frame a new window
            // is kept hidden for, so it opens centred
            const ImVec2 end = FUCK::GetItemRectMax();
            fittedSize = ImVec2(FUCK::Scale(POPUP_WIDTH) + padding.x * 2.0f, end.y - pos.y + padding.y);
        }

        bool IsOpen() const override
        {
            return visible;
        }

        void SetOpen(bool a_open) override
        {
            // closed once shown, by clicking away as much as by Confirm, it's been seen
            if (!a_open && visible && !Settings::values.tutorialSeen) {
                Settings::values.tutorialSeen = true;
                Settings::Save();
            }
            visible = a_open;
        }

        ImVec2 GetDefaultSize() const override
        {
            return FUCK::Scale(POPUP_WIDTH, 0.0f);
        }

        // centred by the size it fits itself to. FUCK places a window that can't be moved here every frame
        ImVec2 GetDefaultPos() const override
        {
            const auto screen = FUCK::GetDisplaySize();
            return ImVec2((screen.x - fittedSize.x) * 0.5f, (screen.y - fittedSize.y) * 0.5f);
        }

        // FUCK asks for these whenever it checks its windows, not only before drawing this one, so nothing's set here. closed by clicking
        // anywhere else
        FUCK::WindowFlags GetFlags() const override
        {
            return FUCK::WindowFlags::kNoDecoration | FUCK::WindowFlags::kNoResize | FUCK::WindowFlags::kNoMove | FUCK::WindowFlags::kExtendBorder |
                   FUCK::WindowFlags::kAutoResize | FUCK::WindowFlags::kCloseOnClickOutside;
        }

        bool OnAsyncInput(const void* a_events) override
        {
            for (const auto key : CLOSE_KEYS) {
                if (FUCK::IsInputPressed(a_events, key)) {
                    SetOpen(false);
                    return true;
                }
            }

            return false;
        }

    private:
        std::atomic_bool visible = false;
        ImVec2 fittedSize{ 0.0f, 0.0f };
    };

    // FUCK calls OnClose when the page is left or the menu shuts, the controls box goes with it
    class SettingsTool final : public FUCK::SimpleTool
    {
    public:
        using SimpleTool::SimpleTool;

        void OnClose() override
        {
            ControlsWindow::GetSingleton()->SetOpen(false);
        }
    };

    // the field of view framed menus show, which a framed one open shows at once, framed afresh to fit it
    void StartFovSlider(MenuCamera* camera)
    {
        constexpr float FOV_MIN = 20.0f;
        constexpr float FOV_MAX = 120.0f;

        if (FUCK::SliderFloat("$SPII_StartFov"_T, &Settings::values.startFov, FOV_MIN, FOV_MAX, "%.0f")) {
            Settings::Save();
            camera->ApplyStartView();
            camera->ApplyFraming();  // the framing's size goes with it (FovZoom)
        }
        FUCK::SetTooltip("$SPII_StartFovTT"_T);
    }

    // a group of sliders' node, closed to start with, so the checkboxes around it stand out, with a button at the end of its line putting
    // them back, only there once they're moved, and greyed where they'd do nothing. the node keeps room for the button as wide as it was
    // last drawn, and runs the whole line without it
    bool SliderGroup(const char* label, bool active, bool set, bool& reset)
    {
        static float buttonWidth = FUCK::GetFrameHeight();  // till it's drawn

        reset = false;
        const bool open = FUCK::TreeNodeWithTrailing(label, set ? buttonWidth : 0.0f);
        if (set) {
            FUCK::SameLine();
            FUCK::PushID(label);
            FUCK::BeginDisabled(!active);
            reset = FUCK::SmallButton(ICON_FA_ROTATE_LEFT);
            FUCK::EndDisabled();
            FUCK::PopID();
            buttonWidth = FUCK::GetItemRectSize().x;
            FUCK::SetTooltip("$SPII_ResetSlidersTT"_T);
        }
        return open;
    }

    // live in any item menu (or book menu) open underneath. whole numbers: the position dragged in the movie's pixels, over a whole
    // screen either way, and the size as a percentage, from 1
    bool ItemSliders(const char* id, float& x, float& y, float& scale, const char* help)
    {
        constexpr float MOVIE_HEIGHT = 720.0f;  // the menus' height in the movie's pixels, its width going with the screen's shape
        constexpr float WIDE_SCREEN  = 16.0f / 9.0f;
        constexpr float DRAG_SPEED   = 1.0f;    // movie pixels for each pixel the mouse moves
        constexpr float LARGEST      = 2.0f;
        constexpr float PERCENT      = 100.0f;

        // a whole screen's width and height either way, so wherever the card or preview starts, any spot on the screen can be reached
        const ImVec2 screen = FUCK::GetDisplaySize();
        const float aspect  = screen.y > 0.0f ? screen.x / screen.y : WIDE_SCREEN;
        const float across  = MOVIE_HEIGHT * aspect;
        const float up      = MOVIE_HEIGHT;

        FUCK::PushID(id);
        bool changed = false;
        if (FUCK::DragFloat("$SPII_SliderX"_T, &x, DRAG_SPEED, -across, across, "%.0f")) {
            x = std::clamp(x, -across, across);  // a typed-in value isn't held to the range
            changed = true;
        }
        FUCK::SetTooltip(help);
        if (FUCK::DragFloat("$SPII_SliderZ"_T, &y, DRAG_SPEED, -up, up, "%.0f")) {
            y = std::clamp(y, -up, up);
            changed = true;
        }
        FUCK::SetTooltip(help);
        if (FUCK::ScaledSliderFloat("$SPII_SliderScale"_T, &scale, Settings::MIN_ITEM_SCALE, LARGEST, PERCENT)) {
            scale = std::max(scale, Settings::MIN_ITEM_SCALE);  // a typed-in value isn't held to the slider's range
            changed = true;
        }
        FUCK::SetTooltip(help);
        FUCK::PopID();
        if (changed) {
            Settings::Save();
        }
        return changed;
    }

    void BeginSection(const char* title)
    {
        FUCK::SeparatorText(title);
        FUCK::Indent();
    }

    void EndSection()
    {
        FUCK::Unindent();
    }

    void DrawSettingsTab();
    void DrawAdvancedTab();

    // the help and resets, on a line of their own under the settings, spread across it: the help at the start, Reset Camera in the
    // middle and Reset Defaults at the end, by their widths as last drawn, on whole pixels so they hold still
    void DrawButtons(MenuCamera* camera)
    {
        auto& values = Settings::values;

        static float resetCameraWidth   = 0.0f;
        static float resetDefaultsWidth = 0.0f;
        const float  lineX              = FUCK::GetCursorPos().x;
        const float  lineWidth          = FUCK::GetContentRegionAvail().x;
        if (FUCK::Button("$SPII_ShowControls"_T)) {
            SettingsUI::ShowControls();
        }
        FUCK::SetTooltip("$SPII_ShowControlsTT"_T);
        if (values.cameraControls) {
            FUCK::SameLine();
            FUCK::DrawCameraHelpMarker(HELP_FLAGS);
        }

        // the Adjust section's own settings back to their defaults, and the camera with them: the moves made in a menu open now, and
        // the view Remember Camera kept, which can't be seen from here, so it's offered while Remember Camera's on
        const Settings::Values defaults;
        const bool adjusted = values.startFov != defaults.startFov || values.frameShift != defaults.frameShift ||
                              values.frameShiftY != defaults.frameShiftY || values.tilt != defaults.tilt;
        const bool moved    = camera->HasCamera() && FUCK::IsCameraModified(camera);
        FUCK::SameLine();
        FUCK::SetCursorPosX(std::floor(lineX + (lineWidth - resetCameraWidth) * 0.5f));
        FUCK::BeginDisabled(!adjusted && !moved && !values.rememberCamera);
        if (FUCK::Button("$SPII_ResetCamera"_T)) {
            values.startFov    = defaults.startFov;
            values.frameShift  = defaults.frameShift;
            values.frameShiftY = defaults.frameShiftY;
            values.tilt        = defaults.tilt;
            Settings::Save();
            FUCK::ForgetRememberedCamera();
            camera->ApplyFraming();
            camera->ApplyStartView();
            camera->ResetCamera();
        }
        FUCK::EndDisabled();
        resetCameraWidth = FUCK::GetItemRectSize().x;
        FUCK::SetTooltip("$SPII_ResetCameraTT"_T);

        FUCK::SameLine();
        FUCK::SetCursorPosX(std::floor(lineX + lineWidth - resetDefaultsWidth));
        if (FUCK::Button("$SPII_ResetDefaults"_T)) {
            Settings::SetDefaults();
            Settings::Save();
            EventProcessor::GetSingleton()->ApplyLiveSettings();
            camera->ApplyAnimation();
            camera->ApplyFraming();
            camera->ApplyStartView();
            camera->ResetCamera();
            camera->ApplyItemHiding();
            ItemDisplay::UpdateBook();
        }
        resetDefaultsWidth = FUCK::GetItemRectSize().x;
        FUCK::SetTooltip("$SPII_ResetDefaultsTT"_T);
    }

    void DrawSettings()
    {
        auto& values = Settings::values;

        // at the tab row's far end, centred on it, by its size as last drawn
        const ImVec4 ON{ 0.2f, 0.8f, 0.2f, 1.0f };   // green
        const ImVec4 OFF{ 0.8f, 0.2f, 0.2f, 1.0f };  // red
        static ImVec2 enableSize{};
        const ImVec2 row   = FUCK::GetCursorPos();
        const float  avail = FUCK::GetContentRegionAvail().x;

        FUCK::SetCursorPos(ImVec2(row.x + avail - enableSize.x, row.y + (FUCK::GetFrameHeight() - enableSize.y) * 0.5f));
        FUCK::PushStyleColor(ImGuiCol_Text, values.enabled ? ON : OFF);
        const bool toggled = FUCK::Checkbox("$SPII_Enable"_T, &values.enabled, false);
        FUCK::PopStyleColor();
        enableSize = FUCK::GetItemRectSize();
        FUCK::SetTooltip("$SPII_EnableTT"_T);
        FUCK::SetCursorPos(row);
        if (toggled) {
            Settings::Save();
            EventProcessor::GetSingleton()->ApplyLiveSettings();
            MenuCamera::GetSingleton()->ApplyItemHiding();
            ItemDisplay::UpdateBook();
        }

        // greyed while off, the tabs still free to look through, and kept clear of Enable
        if (FUCK::BeginTabBarWithTrailing("##Tabs", enableSize.x)) {
            if (FUCK::BeginTabItem("$SPII_TabSettings"_T)) {
                FUCK::BeginDisabled(!values.enabled);
                DrawSettingsTab();
                FUCK::EndDisabled();
                FUCK::EndTabItem();
            }
            if (FUCK::BeginTabItem("$SPII_TabAdvanced"_T)) {
                FUCK::BeginDisabled(!values.enabled);
                DrawAdvancedTab();
                FUCK::EndDisabled();
                FUCK::EndTabItem();
            }
            FUCK::EndTabBar();
        }

        // Preview Spells, Show in Magic and Auto-Adjustment decide the 3D spell's hiding with the menus closed
        MenuCamera::GetSingleton()->UpdateSpellHiding();
    }

    // a section across both columns, its rows side by side in two. each column's indented in its own cell, as a column's own section is
    // (BeginSection), so the checkboxes line up with those under a section in one column
    bool BeginWideSection(const char* title, const char* id)
    {
        FUCK::SeparatorText(title);
        return BeginCheckboxes(id);
    }

    void WideColumn(bool first)
    {
        if (!first) {
            FUCK::Unindent();
        }
        FUCK::TableNextColumn();
        FUCK::Indent();
    }

    void EndWideSection()
    {
        FUCK::Unindent();
        FUCK::EndTable();
    }

    // what's shown and where, which takes effect in the menu that's open too, and the items hidden
    void DrawSettingsTab()
    {
        auto& values = Settings::values;
        auto* camera = MenuCamera::GetSingleton();
        bool  menus  = false;

        if (BeginWideSection("$SPII_General"_T, "##General")) {
            WideColumn(true);
            Checkbox("$SPII_HideObstructions"_T, values.hideObstructions, "$SPII_HideObstructionsTT"_T);
            if (Checkbox("$SPII_Animate"_T, values.animateCharacter, "$SPII_AnimateTT"_T)) {
                camera->ApplyAnimation();
            }
            Checkbox("$SPII_SeparatePose"_T, values.separatePose, "$SPII_SeparatePoseTT"_T);
            Checkbox("$SPII_SneakVignette"_T, values.sneakVignette, "$SPII_SneakVignetteTT"_T);

            WideColumn(false);
            // with Skyrim Souls, a line on its own option to pause menus in combat, which decides whether a fight goes on behind them
            static const bool skyrimSouls = GetModuleHandleW(L"SkyrimSoulsRE.dll") != nullptr;
            const std::string combatHelp  = skyrimSouls ? std::string("$SPII_ShowInCombatTT"_T) + "\n" + "$SPII_ShowInCombatSoulsTT"_T :
                                                          std::string("$SPII_ShowInCombatTT"_T);
            menus |= Checkbox("$SPII_ShowInCombat"_T, values.showInCombat, combatHelp.c_str());
            if (skyrimSouls) {
                Checkbox("$SPII_TurnOnStop"_T, values.turnOnStop, "$SPII_TurnOnStopTT"_T);
            }
            if (Checkbox("$SPII_UpperBody"_T, values.upperBody, "$SPII_UpperBodyTT"_T)) {
                camera->ApplyUpperBody();
            }
            Checkbox("$SPII_TurnCharacter"_T, values.turnCharacter, "$SPII_TurnCharacterTT"_T);
            EndWideSection();
        }

        if (BeginWideSection("$SPII_Menus"_T, "##Menus")) {
            WideColumn(true);
            menus |= Checkbox("$SPII_ShowInventory"_T, values.showInventory, "$SPII_ShowInventoryTT"_T);
            menus |= Checkbox("$SPII_ShowMagic"_T,     values.showMagic,     "$SPII_ShowMagicTT"_T);
            FUCK::Indent();
            FUCK::BeginDisabled(!values.showMagic);
            Checkbox("$SPII_PreviewSpell"_T, values.previewSpell, "$SPII_PreviewSpellTT"_T);
            FUCK::EndDisabled();
            FUCK::Unindent();
            menus |= Checkbox("$SPII_ShowBooks"_T, values.showBooks, "$SPII_ShowBooksTT"_T);

            WideColumn(false);
            menus |= Checkbox("$SPII_ShowCrafting"_T, values.showCrafting, "$SPII_ShowCraftingTT"_T);
            menus |= Checkbox("$SPII_ShowBarter"_T,   values.showBarter,   "$SPII_ShowBarterTT"_T);
            FUCK::Indent();
            FUCK::BeginDisabled(!values.showBarter);
            Checkbox("$SPII_ShowMerchant"_T, values.showMerchant, "$SPII_ShowMerchantTT"_T);
            // Apparel Preview shows its pieces on the player in barter
            static const bool apparelPreview = GetModuleHandleW(L"ApparelPreview.dll") != nullptr;
            if (apparelPreview && Settings::CanHideApparelPreviewItems()) {
                Checkbox("$SPII_HideApparelPreviewItems"_T, values.hideAppPrevItems, "$SPII_HideApparelPreviewItemsTT"_T);
            }
            FUCK::EndDisabled();
            FUCK::Unindent();
            EndWideSection();
        }

        if (BeginCheckboxes("##AlsoShowIn")) {
            FUCK::TableNextColumn();
            BeginSection("$SPII_AlsoShowIn"_T);
            menus |= Checkbox("$SPII_ShowContainers"_T, values.showContainers, "$SPII_ShowContainersTT"_T);
            menus |= Checkbox("$SPII_ShowFollowers"_T,  values.showFollowers,  "$SPII_ShowFollowersTT"_T);
            menus |= Checkbox("$SPII_ShowGifts"_T,      values.showGifts,      "$SPII_ShowGiftsTT"_T);
            menus |= Checkbox("$SPII_ShowPickpocket"_T, values.showPickpocket, "$SPII_ShowPickpocketTT"_T);
            EndSection();
            FUCK::TableNextColumn();
            BeginSection("$SPII_Items"_T);
            // the card and 3D item hidden in each menu, a row for each
            {
                bool* const       settings[]{ &values.hidePreviewItems, &values.hideCardItems, &values.hidePreviewMagic, &values.hideCardMagic };
                bool              hidden[std::size(settings)];
                const char* const columns[]{ "$SPII_HideItemPreview"_T, "$SPII_HideItemCard"_T };
                const char* const rows[]{ "$SPII_HideInItems"_T, "$SPII_ShowMagic"_T };
                const char* const tooltips[]{ "$SPII_HideItemPreviewTT"_T, "$SPII_HideItemCardTT"_T };
                for (std::size_t i = 0; i < std::size(settings); ++i) {
                    hidden[i] = *settings[i];
                }

                if (FUCK::CheckboxGrid("HideItems", "$SPII_HideItems"_T, columns, rows, hidden, tooltips)) {
                    for (std::size_t i = 0; i < std::size(settings); ++i) {
                        *settings[i] = hidden[i];
                    }
                    Settings::Save();
                    camera->ApplyItemHiding();
                }
            }
            EndSection();

            FUCK::EndTable();
        }
        if (menus) {
            EventProcessor::GetSingleton()->ApplyLiveSettings();
            ItemDisplay::UpdateBook();  // Books moves where a book read in the world opens
        }

        FUCK::Separator();
        DrawButtons(camera);
    }

    // the item card, 3D item and book fitted to the screen, the camera, and FUCK's camera controls
    void DrawAdvancedTab()
    {
        auto& values = Settings::values;
        auto* camera = MenuCamera::GetSingleton();
        if (BeginCheckboxes("##Advanced")) {
            FUCK::TableNextColumn();
            BeginSection("$SPII_Items"_T);
            // the sliders nudge each from where it's fitted, so they're greyed without the fitting, or where it's hidden everywhere
            const auto isSet = [](float x, float y, float scale) { return x != 0.0f || y != 0.0f || scale != 1.0f; };
            bool       reset = false;

            if (Checkbox("$SPII_FitBook"_T, values.autoAdjustBook, "$SPII_FitBookTT"_T)) {
                ItemDisplay::UpdateBook();
            }
            const bool book     = values.autoAdjustBook;
            const bool bookOpen = SliderGroup("$SPII_BookModel"_T, book, isSet(values.bookX, values.bookY, values.bookScale), reset);
            if (reset) {
                values.bookX     = 0.0f;
                values.bookY     = 0.0f;
                values.bookScale = 1.0f;
                Settings::Save();
                ItemDisplay::UpdateBook();
            }
            if (bookOpen) {
                FUCK::BeginDisabled(!book);
                if (ItemSliders("BookModel", values.bookX, values.bookY, values.bookScale, "$SPII_BookModelTT"_T)) {
                    ItemDisplay::UpdateBook();
                }
                FUCK::EndDisabled();
                FUCK::TreePop();
            }

            Checkbox("$SPII_FitCard"_T, ItemDisplay::AutoAdjustSetting(), "$SPII_FitCardTT"_T);
            const bool fitted      = ItemDisplay::AutoAdjustSetting();
            // only where there's no room for the spell beside the player holding theirs up, which wider screens leave
            if (MenuCamera::IsNarrowScreen()) {
                FUCK::Indent();
                FUCK::BeginDisabled(!fitted || !values.previewSpell);
                Checkbox("$SPII_HideSpell3D"_T, values.hideSpell3D, "$SPII_HideSpell3DTT"_T);
                FUCK::EndDisabled();
                FUCK::Unindent();
            }
            const bool preview     = fitted && !(values.hidePreviewItems && values.hidePreviewMagic);
            const bool previewOpen = SliderGroup("$SPII_ItemPreview"_T, preview,
                isSet(values.itemPreviewX, values.itemPreviewY, values.itemPreviewScale), reset);
            if (reset) {
                values.itemPreviewX     = 0.0f;
                values.itemPreviewY     = 0.0f;
                values.itemPreviewScale = 1.0f;
                Settings::Save();
            }
            if (previewOpen) {
                FUCK::BeginDisabled(!preview);
                ItemSliders("ItemPreview", values.itemPreviewX, values.itemPreviewY, values.itemPreviewScale, "$SPII_ItemPreviewTT"_T);
                FUCK::EndDisabled();
                FUCK::TreePop();
            }

            const bool card     = fitted && !(values.hideCardItems && values.hideCardMagic);
            const bool cardOpen = SliderGroup("$SPII_ItemCard"_T, card,
                isSet(values.itemCardX, values.itemCardY, values.itemCardScale) || values.benchLabelX != 0.0f || values.benchLabelY != 0.0f, reset);
            if (reset) {
                values.itemCardX     = 0.0f;
                values.itemCardY     = 0.0f;
                values.itemCardScale = 1.0f;
                values.benchLabelX   = 0.0f;
                values.benchLabelY   = 0.0f;
                Settings::Save();
            }
            if (cardOpen) {
                FUCK::BeginDisabled(!card);
                ItemSliders("ItemCard", values.itemCardX, values.itemCardY, values.itemCardScale, "$SPII_ItemCardTT"_T);
                FUCK::Separator();
                const ImVec2 screen = FUCK::GetDisplaySize();
                const float  across = 720.0f * (screen.y > 0.0f ? screen.x / screen.y : 16.0f / 9.0f);
                if (FUCK::DragFloat("$SPII_BenchLabelX"_T, &values.benchLabelX, 1.0f, -across, across, "%.0f")) {
                    Settings::Save();
                }
                FUCK::SetTooltip("$SPII_BenchLabelXTT"_T);
                if (FUCK::DragFloat("$SPII_BenchLabelY"_T, &values.benchLabelY, 1.0f, -720.0f, 720.0f, "%.0f")) {
                    Settings::Save();
                }
                FUCK::SetTooltip("$SPII_BenchLabelYTT"_T);
                FUCK::EndDisabled();
                FUCK::TreePop();
            }
            EndSection();

            FUCK::TableNextColumn();
            BeginSection("$SPII_Camera"_T);
            Checkbox("$SPII_CameraControls"_T, values.cameraControls, "$SPII_CameraControlsTT"_T);
            Checkbox("$SPII_RememberCamera"_T, values.rememberCamera, "$SPII_RememberCameraTT"_T);
            FUCK::Indent();
            FUCK::BeginDisabled(!values.rememberCamera);
            Checkbox("$SPII_RememberFacing"_T, values.rememberFacing, "$SPII_RememberFacingTT"_T);
            FUCK::EndDisabled();
            FUCK::Unindent();
            EndSection();

            BeginSection("$SPII_Adjust"_T);
            StartFovSlider(camera);
            // dragged, in half the screen's height, either way up to 4 of them. a mouse pixel moves it about a pixel and a half at 1440p
            constexpr float FRAME_SHIFT_RANGE = 4.0f;
            constexpr float FRAME_SHIFT_SPEED = 0.002f;
            if (FUCK::DragFloat("$SPII_HorizontalOffset"_T, &values.frameShift, FRAME_SHIFT_SPEED, -FRAME_SHIFT_RANGE, FRAME_SHIFT_RANGE, "%.3f")) {
                values.frameShift = std::clamp(values.frameShift, -FRAME_SHIFT_RANGE, FRAME_SHIFT_RANGE);
                Settings::Save();
                camera->ApplyFraming();
            }
            FUCK::SetTooltip("$SPII_HorizontalOffsetTT"_T);
            if (FUCK::DragFloat("$SPII_VerticalOffset"_T, &values.frameShiftY, FRAME_SHIFT_SPEED, -FRAME_SHIFT_RANGE, FRAME_SHIFT_RANGE, "%.3f")) {
                values.frameShiftY = std::clamp(values.frameShiftY, -FRAME_SHIFT_RANGE, FRAME_SHIFT_RANGE);
                Settings::Save();
                camera->ApplyFraming();
            }
            FUCK::SetTooltip("$SPII_VerticalOffsetTT"_T);
            // degrees down, either way to straight down or up short of the pitch FUCK clamps at
            constexpr float TILT_RANGE = 60.0f;
            constexpr float TILT_SPEED = 0.1f;
            if (FUCK::DragFloat("$SPII_TiltOffset"_T, &values.tilt, TILT_SPEED, -TILT_RANGE, TILT_RANGE, "%.1f")) {
                values.tilt = std::clamp(values.tilt, -TILT_RANGE, TILT_RANGE);
                Settings::Save();
                camera->ApplyStartView();
            }
            FUCK::SetTooltip("$SPII_TiltOffsetTT"_T);
            EndSection();

            // FUCK's shared camera settings, its speeds under its own Camera Feel header
            BeginSection("$SPII_Controls"_T);
            FUCK::DrawCameraSettings(FUCK::CameraSettingsFlags::kSpeeds);
            EndSection();

            FUCK::EndTable();
        }
    }

    // another plugin's panel (Menu Studio) saving these through FUCK: read again, and shown at once as SPII's own page would
    void OnSettingsSaved(const char* plugin, const char* savedBy, bool keybinds, void*)
    {
        const std::string_view self = FUCK::g_pluginName;
        if (keybinds || !plugin || plugin != self || (savedBy && savedBy == self)) {
            return;
        }

        const float startFov = Settings::values.startFov;
        const float tilt     = Settings::values.tilt;
        Settings::Load();

        auto* camera = MenuCamera::GetSingleton();
        EventProcessor::GetSingleton()->ApplyLiveSettings();
        camera->ApplyAnimation();
        camera->ApplyFraming();
        ItemDisplay::UpdateBook();
        if (Settings::values.startFov != startFov || Settings::values.tilt != tilt) {
            camera->ApplyStartView();
        }
    }
}

namespace SettingsUI
{
    void Register()
    {
        // Connect() logs why it failed
        if (!FUCK::Connect(SKSE::GetPluginName().data())) {
            return;
        }

        // FUCK's ready-made page at the top level under the mod's name, made after Connect() so it's translated. kept for the session, as FUCK holds onto it
        static SettingsTool settings("$SPII_Title"_T, "", DrawSettings);
        FUCK::RegisterTool(&settings);
        FUCK::RegisterWindow(ControlsWindow::GetSingleton());
        // listeners are told apart by their userdata, so it's one of SPII's own
        FUCK::AddSettingsListener(&settings, OnSettingsSaved);
    }

    void ShowControls()
    {
        ControlsWindow::GetSingleton()->SetOpen(true);
    }

    void HideControls()
    {
        ControlsWindow::GetSingleton()->SetOpen(false);
    }
}