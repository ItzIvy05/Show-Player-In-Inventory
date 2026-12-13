#pragma once

// watches for the menus the player is shown in, through FUCK's menu listener
class EventProcessor final : public REX::Singleton<EventProcessor>
{
public:
    void Register();
    void ApplyLiveSettings();

    // a menu the player could be shown in is open, shown or not
    [[nodiscard]] bool IsMenuOpen() const { return menuOpen; }

    // a book read from an item menu is open, which closed that menu and keeps its camera going till it's back
    [[nodiscard]] bool IsBookOverMenu() const { return bookOverMenu; }

    // Fitting Room's outfit editor is open, which can open over the magic menu
    [[nodiscard]] bool IsFittingRoomOpen() const { return fittingRoomOpen; }

private:
    // how long after a book from an item menu is put away the camera waits for the game to open that menu again
    static constexpr int BOOK_REOPEN_FRAMES = 30;

    void OnMenu(std::string_view menuName, bool opening);
    void QueueStop(int frames);
    void StopAfter(std::uint32_t generation, int frames);

    FUCK::MenuEventListener listener;
    FUCK::WindowEventListener windowListener;
    std::string activeMenu;
    std::uint32_t stopGeneration = 0;
    bool menuOpen = false;
    bool tweenOpen = false;
    bool bookOverMenu = false;
    bool fittingRoomOpen = false;
};
