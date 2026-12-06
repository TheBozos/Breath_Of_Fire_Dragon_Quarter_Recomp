// The port's pages inside the game's own Options screen (runtime/bofdq_menu.cpp), on the title's Options and the camp
// menu's: L1 / R1 turn from Options to Video, Cheats, Warp, Items and Quit Game, drawn by the game's own window code
// (its panels, its font, its row highlight and value frames, its Information line) and driven by the pad.
#pragma once
#include "bozo/app/video_settings.h"
#include "bozo/port.h"

#include <functional>

namespace bofdq::menu
{
    // What the pages reach outside the game (the window build, before the game thread starts; without it, as headless,
    // the Video page says it is not available). Called on the game thread.
    struct Access
    {
        std::function<bozo::app::video::Shared()> videoShared;                   // what is applied, the sizes to offer
        std::function<void(const bozo::app::video::Settings &, bool)> videoPost; // applied at the window's next frame
    };
    void setAccess(Access access);

    void install(bozo::port::Registry &registry);
    // Each frame's end (the game thread): the pages go back to Options once the screen has been closed.
    void frame();
    // The Quit Game page's answer, taken at the frame boundary (the host then stops).
    bool takeQuitRequest();
} // namespace bofdq::menu
