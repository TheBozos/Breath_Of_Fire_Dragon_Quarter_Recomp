// Breath of Fire: Dragon Quarter's cheats: toggles set in the window's Cheats tab (runtime/app/bofdq_cheats_ui.cpp) or,
// for runs without a window, from the environment (BOFDQ_CHEAT_HP=1, BOFDQ_CHEAT_AP=1, BOFDQ_CHEAT_KILLS=1, BOFDQ_CHEAT_DCOUNTER=1,
// BOFDQ_CHEAT_NOISE=1, BOFDQ_WARP=<area hex>[:<n>],
// BOFDQ_WARP_AT=<frame>). Applied on the game's thread: the values at each frame's end, the warp where the player has
// control (runtime/bofdq_cheats.cpp).
#pragma once

#include "bozo/port.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace bofdq::cheats
{
    enum class Cheat
    {
        InfiniteHp, // the party's HP kept at its maximum
        InfiniteAp, // the party's AP kept at its maximum (not Ryu's while he is the dragon)
        OneHitKills, // every enemy's HP kept at 1: the next hit kills it (the game's own death)
        FreezeDCounter, // the D-Counter never rises (Dragon_counter_addition adds nothing positive)
        NoNoise, // the areas' noise (Noise_efct_set's two effects) not made, and taken off the screen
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

    // Items: Save_work's inventory, 4-byte slots at 0x76582a (the item's kind, its id, its count, a byte; id 0 an empty
    // slot; the kind's low 4 bits pick its data table, Item_data_get(kind, id)), as many as the u16 at 0x7657b8;
    // Item_pop finds an item's slot by (kind, id), a stack holding 10. The key items (kind 4: the BioCorp ID, the
    // IndZone IDs, the M/D/C/H/J/V keys) are not in it: their ids, a byte each, in a list of 48 at 0x7657fa
    // (Treasure_check). The slots and the keys (x1) as of the last frame:
    struct Item
    {
        uint8_t id, kind, count;
    };
    std::vector<Item> inventory();
    // An item's name (the game's message block at 0x1150000: per kind, a table of u16 offsets to its names, the
    // table's own offset at the block's +8 + 4 * kind; read once it is loaded), "" when unknown. The kinds: 0 items,
    // 1 weapons, 2 armor, 3 shields, 4 key items (4:1 the BioCorp ID).
    std::string itemName(uint8_t kind, uint8_t id);
    // How many ids a kind has (0 before the names are read).
    size_t itemCount(uint8_t kind);
    // N of an item (kind, id) put in at the next frame's end: on its stack (to 10) or into the first empty slot.
    // BOFDQ_GIVE_ITEM=<kind>:<id>[:<n>][,...] without a window (given at the first frame in an area).
    void giveItem(uint8_t kind, uint8_t id, int count);
    std::string itemStatus();

    // The game thread's frame end: the enabled cheats' writes.
    void apply(uint8_t *ram);
    void install(bozo::port::Registry &registry);
    // The window's Cheats tab (the window build only).
    void registerMenu();
} // namespace bofdq::cheats
