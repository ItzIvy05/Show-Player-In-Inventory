#pragma once

// in a paused menu, the player's world animation graph is parked and an idle one stands in, so a fall, run, or swim carries on
// where it was once the menu closes
namespace MenuPose
{
    void Install();

    // a stand-in's in, so the player's shown at rest
    [[nodiscard]] bool Active();

    // from MenuCamera::Start, in a menu that pauses and shows the player, on foot, before their speed is read
    void Begin(std::string_view menuName);

    // from MenuCamera::Stop, or sooner if the world runs a frame, as it must never run on the stand-in
    void End();

    // each shown frame, after the player's animation is stepped
    void Hold();

    // a load or a new game, as the player's rebuilt without the menu closing
    void Reset();
}
