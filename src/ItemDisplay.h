#pragma once

// the item card and 3D item preview moved and sized by the user's settings, in every item menu, live as the settings change
namespace ItemDisplay
{
    void Update(RE::GFxMovieView* view);
    void UpdateBook();
    void UpdateBookModel(RE::BookMenu* bookMenu);

    void OnMenuOpen(std::string_view menuName);

    // the Auto-Adjustment setting for the last item menu's layout
    [[nodiscard]] bool& AutoAdjustSetting();

    // whether Auto-Adjustment's on for the item menu shown now, by its layout
    [[nodiscard]] bool IsAutoAdjusted();
}
