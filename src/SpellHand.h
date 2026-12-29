#pragma once

#include "API/FUCK_Camera.h"

// in the Magic menu, the hovered spell's casting art in the player's right hand, the left it's equipped in, or both for a spell held in both,
// raised if their hands are down and turned a little towards the view, else in place of what's readied
namespace SpellHand
{
    void Update(FUCK::ICameraClient* client, bool magicMenu, bool readied, float interval);
    void Clear(FUCK::ICameraClient* client);

    // each frame the world runs, ends any art the game only adds after the menu's closed
    void SweepClosed();

    // whether the magic menu's hovered entry is a spell held in a hand, whose own 3D can go as it's shown there
    [[nodiscard]] bool HoversHandSpell();
}
