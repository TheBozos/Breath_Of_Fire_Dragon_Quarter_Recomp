// Breath of Fire: Dragon Quarter's cheats: toggles set in the window's Cheats tab (runtime/app/bofdq_cheats_ui.cpp) or,
// for runs without a window, from the environment (BOFDQ_CHEAT_HP=1, BOFDQ_CHEAT_AP=1, BOFDQ_CHEAT_KILLS=1, BOFDQ_CHEAT_DCOUNTER=1, BOFDQ_WARP=<area hex>[:<n>],
// BOFDQ_WARP_AT=<frame>). Applied on the game's thread: the values at each frame's end, the warp where the player has
// control (runtime/bofdq_cheats.cpp).
#pragma once

#include "bozo/port.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace bofdq::cheats
{
    enum class Cheat
    {
        InfiniteHp, // the party's HP kept at its maximum
        InfiniteAp, // the party's AP kept at its maximum
        OneHitKills, // every enemy's HP kept at 1: the next hit kills it (the game's own death)
        FreezeDCounter, // the D-Counter never rises (Dragon_counter_addition adds nothing positive)
    };
    bool enabled(Cheat cheat);
    void setEnabled(Cheat cheat, bool on);

    // The warp's destinations: every area exit of the game's own (tools/bofdq_warps_gen.py, from the areas' warp_tbl):
    // the area it leads to (kind << 12 | index: 0 X, 1 T, 2 E), the area it is in, the spawn point and facing.
    struct Warp
    {
        uint16_t to, from;
        float x, y, facing;
    };
    extern const Warp kWarps[];
    extern const size_t kWarpCount;
    // A warp to kWarps[index] (or to a point of the area the player is in), made by the game's own Warp_set the next
    // time the player has control: its fade, the area's load, the spawn.
    void requestWarp(size_t index);
    void requestWarpTo(uint16_t area, float x, float y, float facing);
    std::string warpStatus();
    // The area the game is in (0xffff before one is loaded).
    uint16_t area();
    // The D-Counter (hundredths of a percent, 0..10000: 100% ends the game) as of the last frame; set it (the window's
    // reset to 0%), written at the next frame's end.
    int32_t dCounter();
    void setDCounter(int32_t value);
    // The D-Counter's rise in Dragon_counter_addition (its add, a native site): what it adds with the freeze.
    int32_t dCounterDelta(int32_t delta);
    // "X034", "T007", "E001".
    std::string areaName(uint16_t area);

    // The game thread's frame end: the enabled cheats' writes.
    void apply(uint8_t *ram);
    void install(bozo::port::Registry &registry);
    // The window's Cheats tab (the window build only).
    void registerMenu();
} // namespace bofdq::cheats
