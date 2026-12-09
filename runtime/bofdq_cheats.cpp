// Breath of Fire: Dragon Quarter's cheats (bofdq_cheats.h). Every address is the game's own, named by the ELF's symbols.
//
// - HP / AP: Save_work (0x765340), the party as played (Sv_pl_data, 0x2a3420, is only its starting copy): 0x118-byte
//   records (Ryu, Nina, Lin, Bosch): HP at +0x18 and its
//   maximum at +0x64 (u32, as Pl_hp_calc keeps them), AP at +0x1c and its maximum at +0x6a (u16). A record whose
//   maximum is 0 is a member not met yet: left alone. In a battle the member acting has its AP rewritten each frame of
//   its move (game00's btl_move_000_20): the turn's AP (the battle work's +0x8a, 0x550f6a) less what the walk so far
//   cost (+0x20, 0x550f00), into the record (gp - 0x6e2c, 0x2bb144): the turn's AP kept at the cost plus the maximum.
//   Not while Ryu is the dragon: his turns go straight to an action that spends all his AP, and he acts again while
//   any is left, so refilled he acts forever. The game marks the dragon in the battle work's flags (+0xc, 0x550eec:
//   0x4000) and in his battle unit (0x1c0-byte records at 0x5508e0: the form at +0x114 (u16) and +0x176, 4; its
//   Save_work record at +0x16c): game00's specal_dragon_dive (D-Dive) and Battle021_init (the station's battle) set
//   both, specal_cool_down clears them. Those records' AP is left alone while both say so.
// - One-hit kills: Em_status_w (0x7cf9c0): the enemies' status records, 20 of the same layout (the enemy HP window reads
//   an object's through +0x16c, HP at +0x18): a live one's HP (above 1, its maximum set) kept at 1, so the next hit takes
//   it to 0 and the game's own damage code makes the death.
// - D-Counter freeze: Save_work's D-Counter (0x7657ac, hundredths of a percent: 100% is the game's end) is changed only
//   by Dragon_counter_addition (+0x3c, addu v0,v0,s0, then held to 0..10000; it returns 1 at 10000): that add is a native
//   site (runtime/bofdq_port.cpp) adding nothing positive while the freeze is on. A decrease still applies.
// - The warp: the game's own Warp_set(area, x, y, facing) (0x170270), which game_init calls for a loaded game and
//   Pl_warp_set for an area's exits: it fills the warp request (0x76d360) and puts the game in its warp mode, whose
//   Warp loads the area (Area_filecode_get, Cd_read_emi) and spawns the player there; to an area the game is in, it
//   moves the player without a load. Natively it is entered from Pl_map_check (0x15e120), which the player's control
//   calls every frame it has the pad: an override that answers Pl_map_check itself (the area map: X areas only, the map
//   button) and, when a warp is asked for, jumps into Warp_set with its arguments instead, which returns to
//   Pl_map_check's caller. So a warp is only made while the player is in control (never in an event or a battle).
#include "bofdq_cheats.h"

#include "bofdq_bot.h"
#include "bofdq_functions.h"
#include "bozo/ee/dispatcher.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace bofdq::cheats
{
    namespace
    {
        constexpr uint32_t kParty = 0x765340, kRecord = 0x118, kMembers = 4; // Save_work: the party as played
        constexpr uint32_t kEnemies = 0x7cf9c0, kEnemyCount = 20;
        constexpr uint32_t kDCounter = 0x7657ac; // Save_work's D-Counter (int, 0..10000)
        constexpr uint32_t kArea = 0x76d380;        // the area the game is in (u16; 0xffff before)
        constexpr uint32_t kWarpSet = 0x170270;     // Warp_set
        constexpr uint32_t kMapPadNow = 0x7fd9d0;   // (Pl_map_check's: the pad's buttons, the map's button)
        constexpr uint32_t kMapPadButton = 0x7fd88e;
        constexpr uint32_t kGameMode = 0x7fd76c;    // 8: the area map, 3: a battle
        constexpr uint32_t kItems = 0x76582a, kItemSlots = 0x7657b8; // Save_work's inventory: 4-byte slots, their number
        constexpr uint32_t kKeys = 0x7657fa, kKeyCount = 48; // the key items (kind 4): their ids, a byte each, 0 free
        constexpr uint32_t kTurnAp = 0x550f6a, kTurnWalked = 0x550f00, kTurnMember = 0x2bb144; // (a battle's turn)
        constexpr uint32_t kBattlePhase = 0x550ee0; // battle work +0: 7 the action (an attack playing)
        constexpr uint32_t kBattleFlags = 0x550eec, kBattleDragon = 0x4000; // the battle work's +0xc: the dragon's in it
        constexpr uint32_t kUnits = 0x5508e0, kUnit = 0x1c0, kPartyUnits = 3;     // the party's battle units
        constexpr uint16_t kDragonForm = 4;                                      // a unit's form (+0x114): the dragon

        bool fromEnvironment(const char *name)
        {
            const char *e = std::getenv(name);
            return e && *e && *e != '0';
        }
        std::atomic<bool> g_on[5] = {fromEnvironment("BOFDQ_CHEAT_HP"), fromEnvironment("BOFDQ_CHEAT_AP"),
                                     fromEnvironment("BOFDQ_CHEAT_KILLS"), fromEnvironment("BOFDQ_CHEAT_DCOUNTER"),
                                     fromEnvironment("BOFDQ_CHEAT_NOISE")};
        std::atomic<int32_t> g_dCounter{0}, g_setDCounter{-1};

        struct Request
        {
            bool pending = false;
            uint16_t area = 0;
            float x = 0, y = 0, facing = 0;
        };
        std::mutex g_lock;
        Request g_request;
        std::string g_status;
        std::atomic<uint32_t> g_area{0xffff};
        uint64_t g_frames = 0;
        struct Give
        {
            uint8_t kind, id;
            int count;
        };
        std::vector<Give> g_gives;           // (g_lock)
        std::vector<Item> g_inventory;       // (g_lock: the last frame's)
        std::string g_itemStatus;            // (g_lock)
        std::vector<std::string> g_names[5]; // (g_lock: the items' names by kind, read once)
        constexpr uint32_t kMessages = 0x1150000; // the game's message block: the items' names

        uint16_t read16(const uint8_t *ram, uint32_t a); // (below)

        // The names, read from the message block once it holds them (its header: 0x0a, 0x30, 0x800).
        void readNames(const uint8_t *ram)
        {
            if (!g_names[0].empty() || read16(ram, kMessages) != 0x0a || read16(ram, kMessages + 4) != 0x30 ||
                read16(ram, kMessages + 8) != 0x800)
                return;
            for (uint32_t k = 0; k < 5; ++k)
            {
                const uint32_t table = kMessages + (read16(ram, kMessages + 8 + 4 * k) & ~1u);
                const uint32_t count = std::min<uint32_t>(read16(ram, table) / 2, 256);
                for (uint32_t i = 0; i < count; ++i)
                {
                    const uint32_t at = table + read16(ram, table + 2 * i);
                    std::string name;
                    for (uint32_t c = 0; c < 32 && ram[at + c] >= 0x20 && ram[at + c] < 0x7f; ++c)
                        name += static_cast<char>(ram[at + c]);
                    while (!name.empty() && name.back() == ' ')
                        name.pop_back();
                    g_names[k].push_back(name);
                }
            }
        }

        void setStatus(const std::string &s)
        {
            std::lock_guard<std::mutex> lock(g_lock);
            g_status = s;
        }

        uint16_t read16(const uint8_t *ram, uint32_t a)
        {
            uint16_t v;
            std::memcpy(&v, ram + a, 2);
            return v;
        }
        uint32_t read32(const uint8_t *ram, uint32_t a)
        {
            uint32_t v;
            std::memcpy(&v, ram + a, 4);
            return v;
        }

        // BOFDQ_WARP=<area hex>[:<n>][,<area hex>[:<n>]...] (the n-th destination in that area, 0 by default) from
        // BOFDQ_WARP_AT=<frame> (or at once), one every BOFDQ_WARP_EVERY=<frames> (600): warps for runs without a
        // window, a sweep through the game's areas.
        void warpFromEnvironment()
        {
            static size_t next = 0;
            const char *e = std::getenv("BOFDQ_WARP");
            if (!e || !*e)
                return;
            const char *at = std::getenv("BOFDQ_WARP_AT");
            const char *every = std::getenv("BOFDQ_WARP_EVERY");
            const uint64_t first = at ? std::strtoull(at, nullptr, 10) : 0;
            const uint64_t period = every ? std::max<uint64_t>(1, std::strtoull(every, nullptr, 10)) : 600;
            if (g_frames < first + next * period)
                return;
            const char *p = e;
            for (size_t k = 0; k < next && p; ++k)
            {
                p = std::strchr(p, ',');
                p = p ? p + 1 : nullptr;
            }
            if (!p || !*p)
                return;
            ++next;
            char *end = nullptr;
            const unsigned area = static_cast<unsigned>(std::strtoul(p, &end, 16));
            unsigned nth = end && *end == ':' ? static_cast<unsigned>(std::strtoul(end + 1, nullptr, 10)) : 0u;
            for (size_t i = 0; i < kWarpCount; ++i)
                if (kWarps[i].to == area && nth-- == 0)
                {
                    requestWarp(i);
                    std::printf("[bofdq:cheats] frame %llu: warp %zu to %s asked\n", (unsigned long long)g_frames, next,
                                areaName(static_cast<uint16_t>(area)).c_str());
                    return;
                }
            setStatus("BOFDQ_WARP: no destination in area " + areaName(static_cast<uint16_t>(area)));
            std::fprintf(stderr, "[bofdq:cheats] BOFDQ_WARP: no destination in area %04x\n", area);
        }

        // The Save_work record of the party member who is the dragon in this battle (D-Dive, or the station's battle),
        // else 0: the battle work's dragon flag, and the unit whose form is the dragon's.
        uint32_t dragonRecord(const uint8_t *ram)
        {
            if (ram[kGameMode] != 3 || (read32(ram, kBattleFlags) & kBattleDragon) == 0)
                return 0;
            for (uint32_t u = 0; u < kPartyUnits; ++u)
            {
                const uint32_t unit = kUnits + u * kUnit;
                if ((ram[unit] & 1) && read16(ram, unit + 0x114) == kDragonForm)
                    return read32(ram, unit + 0x16c) & 0x1ffffffu;
            }
            return 0;
        }

        // Pl_map_check() (the player's control, each frame): the area map on its button (X areas), as the game does; a
        // warp asked for: Warp_set(area, x, y, facing) entered instead, returning to the caller.
        void plMapCheck(uint8_t *ram, R5900Context *ctx, Runtime *)
        {
            bofdq::bot::noteControl(); // (Ryu is under the player's control this frame)
            Request r;
            {
                std::lock_guard<std::mutex> lock(g_lock);
                r = g_request;
                g_request.pending = false;
            }
            if (r.pending)
            {
                ctx->r[4].ud[0] = r.area;
                ctx->f[12] = r.x;
                ctx->f[13] = r.y;
                ctx->f[14] = r.facing;
                ctx->pc = kWarpSet; // (ra is still the caller's: Warp_set returns there)
                char text[128];
                std::snprintf(text, sizeof text, "warped to %s (%.1f, %.1f)", areaName(r.area).c_str(), r.x, r.y);
                setStatus(text);
                std::printf("[bofdq:cheats] %s\n", text);
                return;
            }
            uint32_t v0 = 0;
            if ((read16(ram, kArea) & 0xf000u) == 0 && (read16(ram, kMapPadNow) & read16(ram, kMapPadButton)) != 0)
            {
                ram[kGameMode] = 8;
                v0 = 1;
            }
            ctx->r[2].ud[0] = v0;
            ctx->pc = ctx->r[31].uw[0];
        }

        // Obj_se_ctrl_tbl_ptr_get(id) (obj_se_ctrl: an object's sound list): Obj_se_ctrl_tbl[kind][index], as the game.
        // An entry of -1 (past the end of its kind's table: a party member whose model was never set, as a warp ahead of
        // the story leaves one, id 0x00ff in X040) is not dereferenced as a list (the game would read address -1): the
        // slot's own address, whose -1 reads as an empty list.
        void objSeCtrlTblPtrGet(uint8_t *ram, R5900Context *ctx, Runtime *)
        {
            const uint32_t id = ctx->r[4].uw[0] & 0xffffu;
            const uint32_t table = read32(ram, 0x299b70u + ((id >> 12) & 0xfu) * 4u) & 0x1ffffffu;
            const uint32_t slot = (table + (id & 0xfffu) * 4u) & 0x1ffffffu;
            const uint32_t list = read32(ram, slot);
            ctx->r[2].ud[0] = list == 0xffffffffu ? slot : list;
            ctx->pc = ctx->r[31].uw[0];
        }
        // The areas' noise (issue 10): Warp's Noise_efct_set(area) (0x20d9f0) makes two of the pulse effects (Pul_efc_w:
        // 256 slots of 0x230 bytes from 0x7d0fa0, the first byte nonzero while in use), its colours from the area's table
        // (0x29b8e0), the slots' addresses kept at 0x7cdd80 and 0x7cdd84 (0: none, as Noise_efct_init leaves them;
        // Noise_efct_param_set and _dflt_set then do nothing). With NoNoise it makes none (PCSX2's "Disable Noise
        // Effect" patch returns at once), and apply() frees the ones an area already has.
        constexpr uint32_t kNoise[2] = {0x7cdd80, 0x7cdd84};
        constexpr uint32_t kPulses = 0x7d0fa0, kPulsesEnd = kPulses + 0x230 * 256;
        void noiseEfctSet(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            if (!enabled(Cheat::NoNoise))
            {
                Noise_efct_set_0x20d9f0(ram, ctx, rt); // a leaf: it returns here
                return;
            }
            for (const uint32_t at : kNoise)
                std::memset(ram + at, 0, 4);
            ctx->pc = ctx->r[31].uw[0];
        }
        void removeNoise(uint8_t *ram)
        {
            for (const uint32_t at : kNoise)
            {
                const uint32_t slot = read32(ram, at) & 0x1ffffffu;
                if (slot == 0)
                    continue;
                if (slot >= kPulses && slot < kPulsesEnd)
                    ram[slot] = 0; // free (Pul_efc_w takes a slot whose first byte is 0)
                std::memset(ram + at, 0, 4);
            }
        }
    } // namespace

    bool enabled(Cheat cheat) { return g_on[static_cast<int>(cheat)].load(std::memory_order_relaxed); }
    void setEnabled(Cheat cheat, bool on) { g_on[static_cast<int>(cheat)].store(on, std::memory_order_relaxed); }

    void requestWarp(size_t index)
    {
        if (index >= kWarpCount)
            return;
        const Warp &w = kWarps[index];
        requestWarpTo(w.to, w.x, w.y, w.facing);
    }

    void requestWarpTo(uint16_t area, float x, float y, float facing)
    {
        {
            std::lock_guard<std::mutex> lock(g_lock);
            g_request = Request{true, area, x, y, facing};
        }
        setStatus("warp to " + areaName(area) + " asked: made when the player has control");
    }

    std::string warpStatus()
    {
        std::lock_guard<std::mutex> lock(g_lock);
        return g_status;
    }

    uint16_t area() { return static_cast<uint16_t>(g_area.load(std::memory_order_relaxed)); }

    int32_t dCounter() { return g_dCounter.load(std::memory_order_relaxed); }
    void setDCounter(int32_t value) { g_setDCounter.store(std::clamp(value, 0, 10000), std::memory_order_relaxed); }
    int32_t dCounterDelta(int32_t delta) { return enabled(Cheat::FreezeDCounter) ? std::min(delta, 0) : delta; }

    std::string areaName(uint16_t area)
    {
        if (area == 0xffff)
            return "none";
        char text[16];
        std::snprintf(text, sizeof text, "%c%03u", "XTE?"[std::min(area >> 12, 3)], area & 0xfffu);
        return text;
    }

    std::vector<Item> inventory()
    {
        std::lock_guard<std::mutex> lock(g_lock);
        return g_inventory;
    }

    void giveItem(uint8_t kind, uint8_t id, int count)
    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (id == 0 || count <= 0)
        {
            g_itemStatus = "an item's id is 1 or more, its count too";
            return;
        }
        g_gives.push_back({kind, id, count});
    }

    std::string itemName(uint8_t kind, uint8_t id)
    {
        std::lock_guard<std::mutex> lock(g_lock);
        const uint8_t k = kind & 0x0fu; // (the high bits: the item's state, unidentified for one: Mikantei_check)
        return k < 5 && id < g_names[k].size() ? g_names[k][id] : std::string();
    }

    size_t itemCount(uint8_t kind)
    {
        std::lock_guard<std::mutex> lock(g_lock);
        return kind < 5 ? g_names[kind].size() : 0;
    }

    std::string itemStatus()
    {
        std::lock_guard<std::mutex> lock(g_lock);
        return g_itemStatus;
    }

    namespace
    {
        // BOFDQ_GIVE_ITEM=<kind>:<id>[:<n>][,...]: given once, at the first frame in an area.
        void itemsFromEnvironment(uint16_t area)
        {
            static bool done = false;
            const char *e = std::getenv("BOFDQ_GIVE_ITEM");
            if (done || !e || !*e || area == 0xffff)
                return;
            done = true;
            for (const char *p = e; *p;)
            {
                char *end = nullptr;
                const unsigned kind = static_cast<unsigned>(std::strtoul(p, &end, 0));
                unsigned id = 0, n = 1;
                if (end && *end == ':')
                    id = static_cast<unsigned>(std::strtoul(end + 1, &end, 0));
                if (end && *end == ':')
                    n = static_cast<unsigned>(std::strtoul(end + 1, &end, 0));
                giveItem(static_cast<uint8_t>(kind), static_cast<uint8_t>(id), static_cast<int>(n));
                p = end && *end == ',' ? end + 1 : (end ? end : p + std::strlen(p));
                if (end && *end && *end != ',')
                    break;
            }
        }

        // The gives asked for, into Save_work's inventory (on the item's stack, else the first empty slot), and the
        // inventory as it is now.
        void applyItems(uint8_t *ram)
        {
            const uint32_t slots = std::min<uint32_t>(read16(ram, kItemSlots), 256);
            std::lock_guard<std::mutex> lock(g_lock);
            readNames(ram);
            for (const Give &g : g_gives)
            {
                int left = g.count;
                if (g.kind == 4) // (a key item: its id into the key list once, Treasure_check's)
                {
                    bool held = false;
                    for (uint32_t i = 0; i < kKeyCount; ++i)
                        held = held || ram[kKeys + i] == g.id;
                    for (uint32_t i = 0; i < kKeyCount && !held; ++i)
                        if (ram[kKeys + i] == 0)
                        {
                            ram[kKeys + i] = g.id;
                            held = true;
                        }
                    left = held ? 0 : left;
                }
                for (uint32_t i = 0; g.kind != 4 && i < slots && left > 0; ++i) // (its stacks first)
                {
                    uint8_t *slot = ram + kItems + 4 * i;
                    if (slot[0] == g.kind && slot[1] == g.id && slot[2] < 10)
                    {
                        const int add = std::min(left, 10 - slot[2]);
                        slot[2] = static_cast<uint8_t>(slot[2] + add);
                        left -= add;
                    }
                }
                for (uint32_t i = 0; g.kind != 4 && i < slots && left > 0; ++i)
                {
                    uint8_t *slot = ram + kItems + 4 * i;
                    if (slot[1] != 0)
                        continue;
                    const int add = std::min(left, 10);
                    slot[0] = g.kind;
                    slot[1] = g.id;
                    slot[2] = static_cast<uint8_t>(add);
                    slot[3] = 0;
                    left -= add;
                }
                char text[128];
                const std::string name = g.kind < 5 && g.id < g_names[g.kind].size() ? g_names[g.kind][g.id] : "?";
                std::snprintf(text, sizeof text, "%s (%u:%u): %d given%s", name.c_str(), g.kind, g.id, g.count - left,
                              left > 0 ? " (the inventory is full)" : "");
                g_itemStatus = text;
                std::printf("[bofdq:cheats] %s\n", text);
            }
            g_gives.clear();
            g_inventory.clear();
            for (uint32_t i = 0; i < slots; ++i)
            {
                const uint8_t *slot = ram + kItems + 4 * i;
                if (slot[1] != 0)
                    g_inventory.push_back({slot[1], slot[0], slot[2]});
            }
            for (uint32_t i = 0; i < kKeyCount; ++i)
                if (ram[kKeys + i] != 0)
                    g_inventory.push_back({ram[kKeys + i], 4, 1});
        }
    } // namespace

    void apply(uint8_t *ram)
    {
        ++g_frames;
        if (enabled(Cheat::NoNoise))
            removeNoise(ram);
        g_area.store(read16(ram, kArea), std::memory_order_relaxed);
        if (const int32_t v = g_setDCounter.exchange(-1, std::memory_order_relaxed); v >= 0)
            std::memcpy(ram + kDCounter, &v, 4);
        {
            int32_t v;
            std::memcpy(&v, ram + kDCounter, 4);
            g_dCounter.store(v, std::memory_order_relaxed);
        }
        warpFromEnvironment();
        itemsFromEnvironment(read16(ram, kArea));
        applyItems(ram);
        const uint32_t dragon = dragonRecord(ram); // (its AP left alone: the dragon acts while any is left)
        for (uint32_t m = 0; m < kMembers; ++m)
        {
            uint8_t *rec = ram + kParty + m * kRecord;
            if (enabled(Cheat::InfiniteHp))
            {
                const uint32_t maxHp = read32(rec, 0x64);
                if (maxHp && read32(rec, 0x18) < maxHp)
                    std::memcpy(rec + 0x18, &maxHp, 4);
            }
            if (enabled(Cheat::InfiniteAp) && kParty + m * kRecord != dragon)
            {
                const uint16_t maxAp = read16(rec, 0x6a);
                if (maxAp && read16(rec, 0x1c) < maxAp)
                    std::memcpy(rec + 0x1c, &maxAp, 2);
            }
        }
        if (enabled(Cheat::InfiniteAp) && ram[kGameMode] == 3)
        {
            const uint32_t member = read32(ram, kTurnMember) & 0x1ffffffu;
            if (member >= kParty && member < kParty + kMembers * kRecord && (member - kParty) % kRecord == 0 &&
                member != dragon)
            {
                const uint16_t want = static_cast<uint16_t>(read16(ram, kTurnWalked) + read16(ram, member + 0x6a));
                if (read16(ram, member + 0x6a) && read16(ram, kTurnAp) < want)
                    std::memcpy(ram + kTurnAp, &want, 2);
            }
        }
        // One-hit kills: a live enemy's HP kept at 1, so the next hit kills it. An enemy no hit hurts (Asimov, the
        // Storage boss, takes 0 from the party's attacks at this point of the story) would stay at 1 for ever: one
        // left at 1 through 30 s of the party's actions (battle phase 7: its attacks playing) is put to 0, which the
        // game then plays out (Asimov's self-destruct count). Only the party's actions count: an enemy put to 0 that no
        // hit has reached is not killed by the game, and the battle never ends (Nina's ward in Trinity: 30 s of its
        // notice, scenes and walks).
        static uint32_t atOne[kEnemyCount] = {};
        const uint32_t actingMember = read32(ram, kTurnMember) & 0x1ffffffu;
        const bool partyAction = ram[kGameMode] == 3 && ram[kBattlePhase] == 7 && actingMember >= kParty &&
                                 actingMember < kParty + kMembers * kRecord;
        if (enabled(Cheat::OneHitKills))
            for (uint32_t e = 0; e < kEnemyCount; ++e)
            {
                uint8_t *rec = ram + kEnemies + e * kRecord;
                const uint32_t one = 1, zero = 0;
                if (read32(rec, 0x64) && read32(rec, 0x18) > 1)
                    std::memcpy(rec + 0x18, &one, 4);
                const bool atOneHp = ram[kGameMode] == 3 && read32(rec, 0x64) && read32(rec, 0x18) == 1;
                atOne[e] = !atOneHp ? 0 : partyAction ? atOne[e] + 1 : atOne[e];
                if (atOne[e] > 1800)
                {
                    std::memcpy(rec + 0x18, &zero, 4);
                    atOne[e] = 0;
                    std::printf("[bofdq:cheats] one-hit kills: enemy %u held at 1 HP through 30 s of attacks: 0\n", e);
                }
            }
        else
            std::fill(std::begin(atOne), std::end(atOne), 0u);
    }

    void install(bozo::port::Registry &registry)
    {
        registry.registerFunction(0x15e120, plMapCheck);         // Pl_map_check
        registry.registerFunction(0x1289a0, objSeCtrlTblPtrGet); // Obj_se_ctrl_tbl_ptr_get
        registry.registerFunction(0x20d9f0, noiseEfctSet);       // Noise_efct_set
    }

#ifndef BOFDQ_WITH_WINDOW
    void registerMenu() {}
#endif
} // namespace bofdq::cheats
