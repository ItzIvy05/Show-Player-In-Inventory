#pragma once

// while the player's shown in a paused menu, their world animation graph is parked and an idle one stands in, so a fall, run or swim
// carries on from where it was caught once the menu closes
namespace MenuPose
{
    void Install();

    // a stand-in's in, so the player's shown at rest, whatever they were doing
    [[nodiscard]] bool Active();

    // from MenuCamera::Start, in a menu that pauses, with the player as the one shown, on foot and out of furniture, before their speed
    // is read
    void Begin(std::string_view menuName);

    // from MenuCamera::Stop. the world running a frame ends it sooner, as it must never run on the stand-in graph
    void End();

    // each shown frame, after the player's animation is stepped
    void Hold();

    // a load or a new game, as the player's rebuilt and no close follows
    void Reset();
}
