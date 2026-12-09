// The story bot (bofdq_bot.h), after Onimusha_Recomp's oni_bot.cpp. Ryu's position is the player object's (Pl_w at
// 0x7fc2a0: x at +0x10, z at +0x18, the warp's units); the area the game's (0x76d380). The stick is the camera's: the
// bot steers by the angle it asks for and learns, frame by frame, how far the camera turns that from where Ryu goes.
#include "bofdq_bot.h"

#include "bofdq_cheats.h"

#include "bozo/host/free_host.h"
#include "bozo/libs/pad.h"

#include <algorithm>
#include <atomic>
#include "bozo/libs/libraries.h"
#include <filesystem>
#include <functional>
#include <queue>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace bofdq::bot
{
    namespace
    {
        using namespace bozo::libs;
        constexpr uint32_t kPlayerX = 0x7fc2b0, kPlayerZ = 0x7fc2b8, kArea = 0x76d380, kGameMode = 0x7fd76c;
        constexpr float kPi = 3.14159265f;

        struct Step
        {
            std::string op;
            std::vector<std::string> args;
            int line = 0;
            bool optional = false; // (written "op?": a time-out goes on to the next step)
        };

        std::atomic<uint16_t> g_buttons{0};
        std::atomic<uint8_t> g_lx{0x80}, g_ly{0x80};

        class BotPad final : public PadInput
        {
        public:
            void read(uint32_t, int player, PadInputState &out) override
            {
                if (player != 0)
                    return;
                out.connected = true;
                out.buttons = g_buttons.load(std::memory_order_relaxed);
                out.lx = g_lx.load(std::memory_order_relaxed);
                out.ly = g_ly.load(std::memory_order_relaxed);
                for (int k = 0; k < 12; ++k)
                    out.pressure[k] = (out.buttons & kPadPressureOrder[k]) ? 255 : 0;
            }
        };

        BotPad g_pad;
        bozo::host::FreeHost *g_host = nullptr;
        std::vector<Step> g_steps;
        size_t g_step = 0;
        uint64_t g_frame = 0, g_stepStart = 0, g_lastControl = 0, g_battleOver = 0;
        bool g_touched = false, g_fought = false; // (the touch step's move made; a battle seen by fight, await, touch)
        bool g_begun = false, g_finished = false, g_stopped = false;
        int g_counter = 0;
        bool g_inBattle = false;

        // Steering: the game turns the stick into Ryu's heading through the camera's yaw (Angle_conv: heading =
        // atan2(stick x, stick y) + pi + the yaw at 0x73b174); in the map's (x, z), Ryu walks toward atan2(dx, dz) =
        // yaw - the stick's angle (0 up, clockwise). Read each frame, so the camera's cuts inside an area follow.
        constexpr uint32_t kCameraYaw = 0x73b174, kCameraTarget = 0x73b1c0;
        // The leader's record (Pl_w's first) and its move state (+4, pl_move's table at 0x28c6a0): 4 plmove_attack.
        constexpr uint32_t kPlayer = 0x7fc2a0;
        constexpr uint8_t kMoveAttack = 4;
        float g_yaw = 0;
        float g_lastX = 0, g_lastZ = 0;
        bool g_steered = false;
        int g_stuck = 0, g_tryDir = 0;

        float readF(const uint8_t *ram, uint32_t a)
        {
            float f;
            std::memcpy(&f, ram + a, 4);
            return f;
        }
        uint16_t read16(const uint8_t *ram, uint32_t a)
        {
            uint16_t v;
            std::memcpy(&v, ram + a, 2);
            return v;
        }
        float wrap(float a)
        {
            while (a > kPi)
                a -= 2 * kPi;
            while (a < -kPi)
                a += 2 * kPi;
            return a;
        }

        uint16_t buttonOf(const std::string &name)
        {
            static const std::pair<const char *, uint16_t> names[] = {
                {"CROSS", kPadCross}, {"CIRCLE", kPadCircle}, {"SQUARE", kPadSquare}, {"TRIANGLE", kPadTriangle},
                {"START", kPadStart}, {"SELECT", kPadSelect}, {"UP", kPadUp}, {"DOWN", kPadDown}, {"LEFT", kPadLeft},
                {"RIGHT", kPadRight}, {"L1", kPadL1}, {"R1", kPadR1}, {"L2", kPadL2}, {"R2", kPadR2}};
            // (several at once joined by '+': L2+CIRCLE, a page held and its pick)
            if (const size_t plus = name.find('+'); plus != std::string::npos)
                return static_cast<uint16_t>(buttonOf(name.substr(0, plus)) | buttonOf(name.substr(plus + 1)));
            for (const auto &[n, b] : names)
                if (name == n)
                    return b;
            return 0;
        }

        void log(const char *fmt, const std::string &detail = {})
        {
            std::printf("[bofdq:bot] frame %llu, step %zu (line %d, %s): %s%s\n", (unsigned long long)g_frame, g_step + 1,
                        g_step < g_steps.size() ? g_steps[g_step].line : 0,
                        g_step < g_steps.size() ? g_steps[g_step].op.c_str() : "end", fmt, detail.c_str());
            std::fflush(stdout);
        }

        void release()
        {
            g_buttons.store(0, std::memory_order_relaxed);
            g_lx.store(0x80, std::memory_order_relaxed);
            g_ly.store(0x80, std::memory_order_relaxed);
            g_steered = false;
        }

        // The stick toward the world angle `world` (atan2(dx, dz)), through the camera's yaw.
        void steer(float world)
        {
            const float a = g_yaw - world;
            g_lx.store(static_cast<uint8_t>(std::lround(128 + 127 * std::sin(a))), std::memory_order_relaxed);
            g_ly.store(static_cast<uint8_t>(std::lround(128 - 127 * std::cos(a))), std::memory_order_relaxed);
            g_steered = true;
        }

        // After a frame of steering: a stride, or a frame held (by a wall, a door, someone in the way).
        void learn(float x, float z)
        {
            const float dx = x - g_lastX, dz = z - g_lastZ;
            if (g_steered && dx * dx + dz * dz > 0.6f && dx * dx + dz * dz < 400.0f)
                g_stuck = 0;
            else if (g_steered)
                ++g_stuck;
            g_lastX = x;
            g_lastZ = z;
        }

        // ---- The area's walls and exits (the collision block at 0x7fcc10: +0 the vertices, (x, z) floats, +4 their
        // count; +8 the segments, 8 bytes: two vertex indices and a word, +0xc their count). A segment's word: 0x1000 a
        // wall, 0x26NN a door, 0x21NN an exit through the area's warp_tbl entry NN (Pl_warp_set's index; the table at
        // the area header's +0, 0x76d390). ----
        constexpr uint32_t kCollision = 0x7fcc10, kAreaHeader = 0x76d390;
        constexpr uint32_t kHito = 0x7f6ba0, kHitoSize = 0x1d0, kHitoCount = 48; // (the people: see people())
        struct Segment
        {
            float x0, z0, x1, z1;
            uint32_t kind;
            bool door = false; // (set by loadNav: see isDoor)
        };
        struct Nav
        {
            uint16_t area = 0xffff;
            std::vector<Segment> segments;
            float minX = 0, minZ = 0;
            int w = 0, h = 0;
            std::vector<uint8_t> open;        // per cell: Ryu fits there
            std::vector<uint8_t> nearSpecial; // per cell: a segment not a wall passes near (a step may cross it)
            std::vector<uint8_t> shut;        // per segment: a door the leader was held at (not walked through again)
        } g_nav;
        constexpr float kCell = 2.0f, kClear = 3.0f; // (a town's walkways are 8 units wide: EndSector's bridges)

        uint32_t read32(const uint8_t *ram, uint32_t a)
        {
            uint32_t v;
            std::memcpy(&v, ram + (a & 0x1ffffffu), 4);
            return v;
        }

        float segmentDistance(const Segment &g, float x, float z)
        {
            const float dx = g.x1 - g.x0, dz = g.z1 - g.z0, len = dx * dx + dz * dz;
            float t = len > 0 ? ((x - g.x0) * dx + (z - g.z0) * dz) / len : 0;
            t = std::clamp(t, 0.0f, 1.0f);
            const float px = g.x0 + t * dx - x, pz = g.z0 + t * dz - z;
            return std::sqrt(px * px + pz * pz);
        }
        bool crosses(const Segment &g, float ax, float az, float bx, float bz)
        {
            auto side = [](float x0, float z0, float x1, float z1, float x, float z) { return (x1 - x0) * (z - z0) - (z1 - z0) * (x - x0); };
            const float d1 = side(g.x0, g.z0, g.x1, g.z1, ax, az), d2 = side(g.x0, g.z0, g.x1, g.z1, bx, bz);
            const float d3 = side(ax, az, bx, bz, g.x0, g.z0), d4 = side(ax, az, bx, bz, g.x1, g.z1);
            return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0));
        }
        // 0x1NNN: walls (0x1000, and the low ones of the dungeons: 0x1100, 0x1200); the rest: exits, doors, shutters
        // (0x21NN, 0x25NN, 0x26NN, 0x4NNN, 0x5NNN), which a path does not cross (beyond them: the void, or the next room).
        bool isWall(const Segment &g) { return (g.kind & 0xf000u) == 0x1000u; }
        // A door: walked through (it opens as one walks into it), unless found shut (Nav::shut). The dungeons' 0x4NNN and
        // 0x5NNN, and a 0x26NN whose warp_tbl entry leads into the same area (a town's rooms; else it is an exit).
        bool isDoor(const Segment &g) { return g.door; }

        // A warp_tbl entry's destinations (Pl_warp_set): the entry's area, or, for 0xF00N, the story's choice of list N
        // (the area header's +0x44: list pointers; a list's records of 0x14 bytes: a scenario flag, the area (+4), where
        // one arrives (+8); the first whose flag is set (Sce_flag_chk) is taken, the flag -1 ending the list): all of
        // them (X02D's lift to LowSector, 2801: entry 1, 0xf000).
        std::vector<uint16_t> warpDestinations(const uint8_t *ram, uint32_t index)
        {
            const uint32_t header = read32(ram, kAreaHeader), table = header ? read32(ram, header) : 0;
            if (!table)
                return {};
            const uint32_t word = read32(ram, table + 16 * index);
            if (((word >> 12) & 0xfu) != 0xfu)
                return {static_cast<uint16_t>(word & 0xffffu)};
            std::vector<uint16_t> out;
            const uint32_t lists = read32(ram, header + 0x44);
            uint32_t record = lists ? read32(ram, lists + 4 * (word & 0xfffu)) : 0;
            for (int n = 0; record && n < 16; ++n, record += 0x14)
            {
                out.push_back(static_cast<uint16_t>(read32(ram, record + 4) & 0xffffu));
                if (read32(ram, record) == 0xffffffffu)
                    break;
            }
            return out;
        }

        void loadNav(const uint8_t *ram, uint16_t area)
        {
            g_nav = Nav{};
            g_nav.area = area;
            const uint32_t vp = read32(ram, kCollision), vn = read32(ram, kCollision + 4);
            const uint32_t sp = read32(ram, kCollision + 8), sn = read32(ram, kCollision + 12);
            if (vn > 20000 || sn > 20000)
                return;
            float maxX = -1e9f, maxZ = -1e9f;
            g_nav.minX = g_nav.minZ = 1e9f;
            for (uint32_t i = 0; i < sn; ++i)
            {
                uint16_t a, b;
                uint32_t kind;
                std::memcpy(&a, ram + ((sp + 8 * i) & 0x1ffffffu), 2);
                std::memcpy(&b, ram + ((sp + 8 * i + 2) & 0x1ffffffu), 2);
                std::memcpy(&kind, ram + ((sp + 8 * i + 4) & 0x1ffffffu), 4);
                if (a >= vn || b >= vn)
                    continue;
                Segment g{readF(ram, (vp + 8 * a) & 0x1ffffffu), readF(ram, (vp + 8 * a + 4) & 0x1ffffffu),
                          readF(ram, (vp + 8 * b) & 0x1ffffffu), readF(ram, (vp + 8 * b + 4) & 0x1ffffffu), kind};
                if ((kind & 0xf000u) == 0x4000u || (kind & 0xf000u) == 0x5000u)
                    g.door = true;
                else if ((kind & 0xff00u) == 0x2600u)
                {
                    const uint32_t header = read32(ram, kAreaHeader), table = header ? read32(ram, header) : 0;
                    g.door = table && (read32(ram, table + 16 * (kind & 0xffu)) & 0xffffu) == area;
                }
                g_nav.segments.push_back(g);
                g_nav.minX = std::min({g_nav.minX, g.x0, g.x1});
                g_nav.minZ = std::min({g_nav.minZ, g.z0, g.z1});
                maxX = std::max({maxX, g.x0, g.x1});
                maxZ = std::max({maxZ, g.z0, g.z1});
            }
            if (g_nav.segments.empty())
                return;
            {
                // The area's ways out, for the log: its special segments and its warp_tbl's destinations.
                std::string text;
                char item[96];
                for (const Segment &g : g_nav.segments)
                    if (!isWall(g))
                    {
                        std::snprintf(item, sizeof item, " %04x (%.0f, %.0f)-(%.0f, %.0f)", g.kind, g.x0, g.z0, g.x1, g.z1);
                        text += item;
                    }
                const uint32_t header = read32(ram, kAreaHeader), table = header ? read32(ram, header) : 0;
                text += "; warp_tbl";
                for (uint32_t i = 0; table && i < 10; ++i)
                {
                    const uint32_t word = read32(ram, table + 16 * i);
                    std::snprintf(item, sizeof item, " %u:%x", i, word);
                    text += item;
                    if (((word >> 12) & 0xfu) == 0xfu && (word >> 16) == 0) // (a choice: its destinations)
                        for (const uint16_t d : warpDestinations(ram, i))
                        {
                            std::snprintf(item, sizeof item, "/%x", d);
                            text += item;
                        }
                }
                log("ways out: ", text);
            }
            g_nav.w = std::min(2048, static_cast<int>((maxX - g_nav.minX) / kCell) + 2);
            g_nav.h = std::min(2048, static_cast<int>((maxZ - g_nav.minZ) / kCell) + 2);
            g_nav.open.assign(static_cast<size_t>(g_nav.w) * g_nav.h, 1);
            // A cell is shut where a wall is nearer its centre than Ryu's clearance (each wall marks its cells).
            for (const Segment &g : g_nav.segments)
            {
                if (!isWall(g))
                    continue;
                const int cx0 = std::max(0, static_cast<int>((std::min(g.x0, g.x1) - kClear - g_nav.minX) / kCell) - 1);
                const int cx1 = std::min(g_nav.w - 1, static_cast<int>((std::max(g.x0, g.x1) + kClear - g_nav.minX) / kCell) + 1);
                const int cz0 = std::max(0, static_cast<int>((std::min(g.z0, g.z1) - kClear - g_nav.minZ) / kCell) - 1);
                const int cz1 = std::min(g_nav.h - 1, static_cast<int>((std::max(g.z0, g.z1) + kClear - g_nav.minZ) / kCell) + 1);
                for (int cz = cz0; cz <= cz1; ++cz)
                    for (int cx = cx0; cx <= cx1; ++cx)
                        if (segmentDistance(g, g_nav.minX + (cx + 0.5f) * kCell, g_nav.minZ + (cz + 0.5f) * kCell) < kClear)
                            g_nav.open[static_cast<size_t>(cz) * g_nav.w + cx] = 0;
            }
            g_nav.nearSpecial.assign(g_nav.open.size(), 0);
            g_nav.shut.assign(g_nav.segments.size(), 0);
            for (const Segment &g : g_nav.segments)
            {
                if (isWall(g))
                    continue;
                const int cx0 = std::max(0, static_cast<int>((std::min(g.x0, g.x1) - g_nav.minX) / kCell) - 2);
                const int cx1 = std::min(g_nav.w - 1, static_cast<int>((std::max(g.x0, g.x1) - g_nav.minX) / kCell) + 2);
                const int cz0 = std::max(0, static_cast<int>((std::min(g.z0, g.z1) - g_nav.minZ) / kCell) - 2);
                const int cz1 = std::min(g_nav.h - 1, static_cast<int>((std::max(g.z0, g.z1) - g_nav.minZ) / kCell) + 2);
                for (int cz = cz0; cz <= cz1; ++cz)
                    for (int cx = cx0; cx <= cx1; ++cx)
                        g_nav.nearSpecial[static_cast<size_t>(cz) * g_nav.w + cx] = 1;
            }
        }

        // A path from (x, z) to (tx, tz) through open cells (A*, 8 neighbours, no step across a wall, around the people
        // standing in the area but the one at the end): its waypoints, reduced to where the way turns. Where (tx, tz) is
        // out of reach (a door in a wall, someone behind a counter), the path ends at the nearest cell reached, then
        // straight on. Empty when there is none.
        constexpr uint32_t kMono = 0x7f3fa0, kMonoSize = 0x160, kMonoCount = 32;
        std::vector<std::pair<float, float>> plan(const uint8_t *ram, float x, float z, float tx, float tz)
        {
            std::vector<std::pair<float, float>> out;
            if (g_nav.w == 0)
                return out;
            std::vector<uint8_t> grid = g_nav.open;
            // In the way: the people (Hito_w) and the objects (Mono_w, 0x160 bytes at 0x7f3fa0, kind 3: the crates of
            // Power One's X01D that held Ryu on the way to its lift, which the walls do not show).
            for (uint32_t k = 0; k < kHitoCount + kMonoCount; ++k)
            {
                const uint32_t b = k < kHitoCount ? kHito + kHitoSize * k : kMono + kMonoSize * (k - kHitoCount);
                if (ram[b] == 0 || (k >= kHitoCount && ram[b] != 3))
                    continue;
                const float px = readF(ram, b + 0x10), pz = readF(ram, b + 0x18);
                if (!(std::fabs(px) < 1e5f && std::fabs(pz) < 1e5f))
                    continue;
                if ((px - tx) * (px - tx) + (pz - tz) * (pz - tz) < 144.0f || (px - x) * (px - x) + (pz - z) * (pz - z) < 49.0f)
                    continue; // (the one to reach, or one Ryu is at already)
                const int c0 = static_cast<int>((px - g_nav.minX) / kCell), r0 = static_cast<int>((pz - g_nav.minZ) / kCell);
                for (int r = std::max(0, r0 - 2); r <= std::min(g_nav.h - 1, r0 + 2); ++r)
                    for (int c = std::max(0, c0 - 2); c <= std::min(g_nav.w - 1, c0 + 2); ++c)
                    {
                        const float cx = g_nav.minX + (c + 0.5f) * kCell - px, cz = g_nav.minZ + (r + 0.5f) * kCell - pz;
                        if (cx * cx + cz * cz < 49.0f)
                            grid[static_cast<size_t>(r) * g_nav.w + c] = 0;
                    }
            }
            auto cell = [](float v, float lo, int n) { return std::clamp(static_cast<int>((v - lo) / kCell), 0, n - 1); };
            auto centre = [](int c, float lo) { return lo + (c + 0.5f) * kCell; };
            // The nearest open cells to the ends (a spawn point may sit at a wall's clearance).
            auto nearestOpen = [&](float px, float pz) {
                const int c0 = cell(px, g_nav.minX, g_nav.w), r0 = cell(pz, g_nav.minZ, g_nav.h);
                for (int radius = 0; radius < 6; ++radius)
                    for (int dr = -radius; dr <= radius; ++dr)
                        for (int dc = -radius; dc <= radius; ++dc)
                        {
                            const int c = c0 + dc, r = r0 + dr;
                            if (c >= 0 && r >= 0 && c < g_nav.w && r < g_nav.h && grid[static_cast<size_t>(r) * g_nav.w + c])
                                return r * g_nav.w + c;
                        }
                return -1;
            };
            const int from = nearestOpen(x, z);
            int to = nearestOpen(tx, tz);
            if (from < 0 || to < 0)
                return out;
            const int n = g_nav.w * g_nav.h;
            std::vector<float> cost(n, 1e30f);
            std::vector<int> back(n, -1);
            using Node = std::pair<float, int>;
            std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
            auto heuristic = [&](int i) {
                const float dx = static_cast<float>(i % g_nav.w - to % g_nav.w), dz = static_cast<float>(i / g_nav.w - to / g_nav.w);
                return std::sqrt(dx * dx + dz * dz);
            };
            cost[from] = 0;
            open.push({heuristic(from), from});
            while (!open.empty())
            {
                const int i = open.top().second;
                open.pop();
                if (i == to)
                    break;
                const int c = i % g_nav.w, r = i / g_nav.w;
                for (int dr = -1; dr <= 1; ++dr)
                    for (int dc = -1; dc <= 1; ++dc)
                    {
                        const int nc = c + dc, nr = r + dr;
                        if ((!dc && !dr) || nc < 0 || nr < 0 || nc >= g_nav.w || nr >= g_nav.h)
                            continue;
                        const int j = nr * g_nav.w + nc;
                        if (!grid[j])
                            continue;
                        if (dc && dr && (!grid[r * g_nav.w + nc] || !grid[nr * g_nav.w + c]))
                            continue; // (no corner cut)
                        float step = (dc && dr) ? 1.4142f : 1.0f;
                        if (g_nav.nearSpecial[i] || g_nav.nearSpecial[j])
                        {
                            const float ax = centre(c, g_nav.minX), az = centre(r, g_nav.minZ);
                            const float bx = centre(nc, g_nav.minX), bz = centre(nr, g_nav.minZ);
                            bool across = false;
                            float extra = 0;
                            for (size_t k = 0; k < g_nav.segments.size(); ++k)
                            {
                                const Segment &g = g_nav.segments[k];
                                if (isWall(g) || !crosses(g, ax, az, bx, bz))
                                    continue;
                                if (isDoor(g) && !g_nav.shut[k])
                                    extra += 4.0f;
                                else
                                    across = true;
                            }
                            if (across)
                                continue;
                            step += extra;
                        }
                        if (cost[i] + step < cost[j])
                        {
                            cost[j] = cost[i] + step;
                            back[j] = i;
                            open.push({cost[j] + heuristic(j), j});
                        }
                    }
            }
            if (back[to] < 0 && to != from)
            {
                // Out of reach: the cell reached nearest the end.
                int best = -1;
                float nearest = 1e30f;
                for (int i = 0; i < n; ++i)
                    if (cost[i] < 1e29f && heuristic(i) < nearest)
                        nearest = heuristic(i), best = i;
                if (best < 0 || best == from)
                    return out;
                to = best;
            }
            std::vector<int> cells;
            for (int i = to; i >= 0; i = back[i])
            {
                cells.push_back(i);
                if (i == from)
                    break;
            }
            std::reverse(cells.begin(), cells.end());
            // Waypoints where the way turns.
            for (size_t k = 1; k < cells.size(); ++k)
            {
                const bool last = k + 1 == cells.size();
                if (!last)
                {
                    const int a = cells[k - 1], b = cells[k], c = cells[k + 1];
                    if (b - a == c - b)
                        continue;
                }
                out.push_back({centre(cells[k] % g_nav.w, g_nav.minX), centre(cells[k] / g_nav.w, g_nav.minZ)});
            }
            out.push_back({tx, tz});
            return out;
        }

        // The exit segment of this area to `to` (its warp_tbl entry's destination): its middle, and the direction
        // across it away from (x, z). A lift's or a ladder's line (0x22NN..0x25NN, 0x28NN, 0x29NN) is not crossed:
        // crossing it shows a caution (plmove_main); the game's decide (CROSS) facing it, which the step presses at the
        // middle, starts the ride (Pl_decide_scr_check: the move state 0xe, an elevator; 9, a ladder), whose end is
        // the warp.
        // `far`: the one farthest from where the step began (an area with two ways to the same one: the other).
        float g_startX = 0, g_startZ = 0;
        bool exitSegment(const uint8_t *ram, uint16_t to, float x, float z, float &mx, float &mz, float &across, bool far = false)
        {
            const uint32_t header = read32(ram, kAreaHeader), table = header ? read32(ram, header) : 0;
            float best = 1e30f;
            bool found = false;
            for (const Segment &g : g_nav.segments)
            {
                if ((g.kind & 0xf000u) != 0x2000u || g.door || !table) // (a way out: 0x21NN an edge, 0x24NN/0x25NN a lift, 0x26NN a door, ...)
                    continue;
                const auto dests = warpDestinations(ram, g.kind & 0xffu);
                if (std::find(dests.begin(), dests.end(), to) == dests.end())
                    continue;
                const float cx = (g.x0 + g.x1) / 2, cz = (g.z0 + g.z1) / 2;
                const float d = far ? -((cx - g_startX) * (cx - g_startX) + (cz - g_startZ) * (cz - g_startZ))
                                    : (cx - x) * (cx - x) + (cz - z) * (cz - z);
                if (d < best)
                {
                    best = d;
                    mx = cx;
                    mz = cz;
                    // The normal pointing away from Ryu's side.
                    float nx = -(g.z1 - g.z0), nz = g.x1 - g.x0;
                    if (nx * (cx - x) + nz * (cz - z) < 0)
                        nx = -nx, nz = -nz;
                    across = std::atan2(nx, nz);
                    found = true;
                }
            }
            if (found)
                return true;
            // No segment: a door that is an object. Where one arrives here from `to` (the other area's exit back, from
            // the warps: at the door) and the way out, opposite the arrival's facing.
            (void)table;
            const uint16_t here = g_nav.area;
            for (size_t i = 0; i < bofdq::cheats::kWarpCount; ++i)
            {
                const auto &w = bofdq::cheats::kWarps[i];
                if (w.to != here || w.from != to)
                    continue;
                mx = w.x;
                mz = w.y;
                across = wrap(w.facing + kPi);
                return true;
            }
            return false;
        }

        // The people of the area (Hito_w: 48 records of 0x1d0 bytes at 0x7f6ba0, byte 0 their kind, 0 free; the position
        // at +0x10, +0x18), for the log.
        std::string people(const uint8_t *ram)
        {
            std::string text;
            char item[64];
            for (uint32_t i = 0; i < kHitoCount; ++i)
            {
                const uint32_t b = kHito + kHitoSize * i;
                if (ram[b] == 0)
                    continue;
                std::snprintf(item, sizeof item, " %u:%u (%.1f, %.1f)", i, ram[b], readF(ram, b + 0x10), readF(ram, b + 0x18));
                text += item;
            }
            return text.empty() ? " none" : text;
        }

        bool nearDoor(float x, float z)
        {
            for (const Segment &g : g_nav.segments)
                if ((g_nav.area >> 12) == 1 && (g.kind & 0xff00u) == 0x2600u && segmentDistance(g, x, z) < 10.0f) // (a town's: a dungeon's CROSS attacks)
                    return true;
            return false;
        }

        // A battle's units (game00's Bpe_ptr_get): the party's 0..2, records of 0x1c0 bytes at 0x5508e0; the enemies'
        // 3..12, records of 0x220 bytes at 0x54f3a0 (btl_enemy_count's table). Byte 0 bit 0: alive; x +0x10, z +0x18.
        // The unit acting: the pointer at gp - 0x6e1c (0x2bb154).
        constexpr uint32_t kBattleParty = 0x5508e0, kBattlePartySize = 0x1c0, kBattleEnemies = 0x54f3a0,
                           kBattleEnemySize = 0x220, kBattleEnemyCount = 10, kBattleActing = 0x2bb154;
        // A battle's turn: the party's acting unit toward the nearest live enemy while it is farther than 8 units (Lin:
        // 30; until held: the turn's move range, the ring drawn where it began), attacks while one is within 16 (Lin:
        // 40) (CIRCLE: LV1
        // attack, 10 AP), and ends the turn when under 10 AP are left, when held out of reach, or after 10 s: TRIANGLE
        // (Turn End: a list of End move, Skip order, Reset All, Cancel), CIRCLE a third of a second later (End move: the
        // command 6), each pressed only while the move phase waits for the pad, again after a second when the turn goes
        // on. The enemies' turns: nothing.
        // The AP the member has: its Save_work record's (gp - 0x6e2c, 0x2bb144), which the battle's move phase keeps at
        // the turn's AP less what the walk cost.
        constexpr uint32_t kBattleMember = 0x2bb144, kBattleWork = 0x550ee0; // (+0 the phase: 4 move, 5 a command; +1 the
        // command: 0..2 the attacks, 3 an item, 6 Turn End, 9 run away; +2 its step: 2 the move phase waiting for the pad)
        // The inventory's first slot (Save_work's, 4 bytes: kind, id, count; a Heal Kit is kind 0, id 11).
        constexpr uint32_t kItemsFirst = 0x76582a;
        // BOFDQ_BOT_DUMP=<dir>:<n>[,<n>...]: the battle's memory at those changes, to <dir>/port_<n>.bin (gp's globals,
        // the enemies, the party and the battle work, the status records, the area's people; the regions
        // tools/pcsx2/pcsx2_seeded.py --dump writes). Change 0 is the touch, after its writes.
        void dumpBattle(const uint8_t *ram, uint32_t count)
        {
            static const std::string dumpSpec = [] { const char *e = std::getenv("BOFDQ_BOT_DUMP"); return std::string(e ? e : ""); }();
            const size_t colon = dumpSpec.rfind(':');
            if (colon == std::string::npos || colon <= 1)
                return;
            bool wanted = false;
            for (size_t at = colon + 1; at < dumpSpec.size();)
            {
                char *end = nullptr;
                wanted |= std::strtoul(dumpSpec.c_str() + at, &end, 10) == count;
                at = static_cast<size_t>(end - dumpSpec.c_str()) + 1;
            }
            if (!wanted)
                return;
            if (FILE *f = std::fopen((dumpSpec.substr(0, colon) + "/port_" + std::to_string(count) + ".bin").c_str(), "wb"))
            {
                for (const auto &[at, n] : {std::pair<uint32_t, uint32_t>{0x2bb000, 0x400}, {0x54f000, 0x2400},
                                            {0x7cf9c0, 0x15e0}, {0x7f6ba0, 0x5700}})
                    std::fwrite(ram + at, 1, n, f);
                std::fclose(f);
            }
        }

        // A party turn with BOFDQ_BOT_SEED (the comparison's battles): decided by the battle's state alone, never by
        // how long a menu has waited, so the same battle takes the same turns whatever the frames between presses. One
        // press (6 frames) at a time, `settled` frames after the last change of phase or unit (BOFDQ_BOT_JITTER), at 0
        // and 20 frames of each second while nothing changes:
        //   the move phase waiting (4, step 2): CIRCLE (the attack's list) with 10 AP or more and an enemy within reach
        //     (16 units; Lin 40), Nina never; out of reach a walk toward it first (below); else TRIANGLE (Turn End's list), CIRCLE 20 frames later (End move);
        //   an attack's list (5, command 0..2, step 2): CIRCLE, its first skill; Turn End's (5, command 6): CIRCLE, End move;
        //   the target (6): CIRCLE.
        // With BOFDQ_BOT_SPELLS=1 also, once each a turn (the unit acting changed):
        //   an item: under half its HP, with a Heal Kit first in the inventory (its list's first), R2+CIRCLE (the page's
        //     Item: the list, 5 command 3 step 1), CIRCLE (the kit), CIRCLE at the target (the user, by default);
        //   Nina's G-Flare with 30 AP or more: CIRCLE (LV1 magic, 5 command 0), CIRCLE (G-Flare), then its placement
        //     (6, step 1): 40 frames in (the cursor takes no input before), the stick beside her (the cursor starts on
        //     her, where it cannot be set), CIRCLE (below); not taken 300 frames in, TRIANGLE back to the move phase,
        //     the turn ended (the move phase's TRIANGLE then CIRCLE timed from its readiness, not the phase's change).
        void seededTurn(const uint8_t *ram, uint64_t t, uint32_t acting, uint64_t settled, bool fresh)
        {
            release();
            const uint8_t phase = ram[kBattleWork], command = ram[kBattleWork + 1], step = ram[kBattleWork + 2];
            const uint64_t since = settled; // (frames since the last change; the jitter's wait is over)
            uint16_t press = 0;
            static const bool spells = [] { const char *e = std::getenv("BOFDQ_BOT_SPELLS"); return e && *e == '1'; }();
            static bool s_magic = false, s_item = false, s_cancel = false; // (this turn's: a spell, an item, given up)
            static int s_intent = 0;                                       // (the action chosen: 1 a spell, 2 an item)
            if (fresh)
                s_magic = s_item = s_cancel = false, s_intent = 0;
            // With spells, a menu's presses are timed from its first frame waiting for the pad, 20 frames on, not from
            // the phase's change: the move phase (4, step 2), a list (5, step 2; the items' step 1), a target (6,
            // command 1). So TRIANGLE (Turn End's list) always comes before CIRCLE (End move), however long the phase
            // took to get ready (a CIRCLE first opens the attack's list, Nina's magic), and a press never comes before
            // the menu reads the pad on either side (PCSX2's magic list gets ready a few frames after the port's: a
            // CIRCLE 2 frames after it opened chose G-Flare in the port, was lost in PCSX2).
            const bool ready = (phase == 4 && step == 2) || (phase == 5 && step == (command == 3 ? 1 : 2)) ||
                               (phase == 6 && command == 1);
            // (the walk waits as long: started at once, Lin's walk came out 4 units shorter in PCSX2, about 5 frames of
            // the stick lost at its start)
            constexpr uint64_t kMargin = 20;
            static uint64_t s_readyAt = 0, s_readyLast = ~0ull;
            if (ready)
            {
                if (s_readyLast == ~0ull || since != s_readyLast + 1)
                    s_readyAt = since;
                s_readyLast = since;
            }
            else
                s_readyLast = ~0ull;
            // (7: no press; the results, phase 9 on, as before)
            const uint64_t window = !spells || phase < 4 || phase > 6 ? since
                                    : !ready || since - s_readyAt < kMargin ? 7 : since - s_readyAt - kMargin;
            // The nearest live enemy's place, from the unit acting.
            const auto nearest = [&](float &nx, float &nz) {
                const float x = readF(ram, acting + 0x10), z = readF(ram, acting + 0x18);
                float best = 1e30f;
                nx = x, nz = z;
                for (uint32_t k = 0; k < kBattleEnemyCount; ++k)
                {
                    const uint32_t b = kBattleEnemies + kBattleEnemySize * k;
                    if ((ram[b] & 1) == 0)
                        continue;
                    const float px = readF(ram, b + 0x10), pz = readF(ram, b + 0x18);
                    const float d = (px - x) * (px - x) + (pz - z) * (pz - z);
                    if (d < best)
                        best = d, nx = px, nz = pz;
                }
                return best;
            };
            if (spells && phase == 4 && step == 2)
            {
                const uint32_t member = read32(ram, kBattleMember) & 0x1ffffffu;
                const uint32_t hp = member ? read32(ram, member + 0x18) : 0, hpMax = member ? read32(ram, member + 0x64) : 0;
                const uint32_t ap = member ? read16(ram, member + 0x1c) : 0;
                const bool kit = ram[kItemsFirst] == 0 && ram[kItemsFirst + 1] == 11 && ram[kItemsFirst + 2] > 0;
                const bool caster = member == 0x765340u + 0x118u;
                const int intent = !s_item && kit && hp * 2 < hpMax ? 2 : !s_magic && !s_cancel && caster && ap >= 30 ? 1 : 0;
                if (intent)
                {
                    if (intent != s_intent)
                    {
                        char text[120];
                        std::snprintf(text, sizeof text, "decide: HP %u/%u, AP %u, %s", hp, hpMax, ap,
                                      intent == 2 ? "a Heal Kit" : "G-Flare");
                        std::printf("[bofdq:bot] frame %llu, %s\n", (unsigned long long)g_frame, text);
                    }
                    s_intent = intent;
                    press = intent == 2 ? static_cast<uint16_t>(kPadR2 | kPadCircle) : kPadCircle;
                    g_buttons.store(window % 60 < 6 || (window % 60 >= 20 && window % 60 < 26) ? press : 0,
                                    std::memory_order_relaxed);
                    return;
                }
            }
            if (spells && s_intent == 2 && phase == 5 && command == 3)
            {
                press = kPadCircle; // (the item list: its first, the kit)
                s_item = true;
            }
            else if (spells && s_intent == 1 && phase == 5 && command == 0)
            {
                press = s_cancel ? kPadTriangle : kPadCircle; // (LV1 magic: G-Flare; given up: back to the move phase)
                s_magic = true;
            }
            else if (spells && s_intent == 1 && phase == 6)
            {
                // G-Flare's placement, beside her across the nearest enemy's line (a circle cannot be set on anyone,
                // and the enemies stand close): the stick a quarter turn left of that enemy 20 frames, then set; not
                // taken (someone there), the stick the other way 40 frames (back past her), then set; still not taken
                // 300 frames in, cancelled.
                float nx, nz;
                nearest(nx, nz);
                const float x = readF(ram, acting + 0x10), z = readF(ram, acting + 0x18);
                const bool first = since >= 40 && since < 60, second = since >= 130 && since < 170;
                if (since >= 300 || s_cancel)
                {
                    s_cancel = true;
                    press = kPadTriangle;
                }
                else if (first || second)
                {
                    const float quarter = 0.785398163f, side = first ? 2 * quarter : -2 * quarter;
                    const float a = g_yaw - (std::atan2(nx - x, nz - z) + side);
                    const float q = std::floor(a / quarter + 0.5f) * quarter;
                    g_lx.store(static_cast<uint8_t>(std::lround(128 + 127 * std::sin(q))), std::memory_order_relaxed);
                    g_ly.store(static_cast<uint8_t>(std::lround(128 - 127 * std::cos(q))), std::memory_order_relaxed);
                    g_buttons.store(0, std::memory_order_relaxed);
                    return;
                }
                else if (since < 70 || (since >= 170 && since < 180))
                {
                    g_buttons.store(0, std::memory_order_relaxed); // (the cursor takes no input before 40 frames)
                    return;
                }
                else
                    press = kPadCircle;
                g_buttons.store((since % 60 >= 24 && since % 60 < 30) || (since % 60 >= 44 && since % 60 < 50) ? press : 0,
                                std::memory_order_relaxed);
                return;
            }
            if (press)
            {
                g_buttons.store(window % 60 < 6 || (window % 60 >= 20 && window % 60 < 26) ? press : 0,
                                std::memory_order_relaxed);
                return;
            }
            if (phase == 4 && step == 2 && spells && since - s_readyAt < kMargin)
            {
                g_buttons.store(0, std::memory_order_relaxed);
                return;
            }
            if (phase == 4 && step == 2)
            {
                const float x = readF(ram, acting + 0x10), z = readF(ram, acting + 0x18);
                float best = 1e30f, nx = x, nz = z;
                for (uint32_t k = 0; k < kBattleEnemyCount; ++k)
                {
                    const uint32_t b = kBattleEnemies + kBattleEnemySize * k;
                    if ((ram[b] & 1) == 0)
                        continue;
                    const float px = readF(ram, b + 0x10), pz = readF(ram, b + 0x18);
                    const float d = (px - x) * (px - x) + (pz - z) * (pz - z);
                    if (d < best)
                        best = d, nx = px, nz = pz;
                }
                const uint32_t member = read32(ram, kBattleMember) & 0x1ffffffu;
                const uint32_t ap = member ? read16(ram, member + 0x1c) : 0;
                const bool gunner = member == 0x765340u + 2u * 0x118u, caster = member == 0x765340u + 0x118u;
                const bool able = !caster && ap >= 10, reach = best <= (gunner ? 1600.0f : 256.0f);
                const bool attack = able && reach;
                // Out of reach: toward the nearest enemy (unless BOFDQ_BOT_STAND=1), the stick on one of 8 directions
                // (the other side's arithmetic, in doubles, then picks the same), until within reach, under 10 AP or
                // held 30 frames (the move's ring, someone in the way).
                static const bool stand = [] { const char *e = std::getenv("BOFDQ_BOT_STAND"); return e && *e == '1'; }();
                static uint64_t s_lastSince = 0;
                static int s_held = 0;
                static float s_lastX = 0, s_lastZ = 0;
                static int s_mode = -1;
                if (since < s_lastSince)
                    s_held = 0, s_lastX = x, s_lastZ = z;
                if (since <= s_lastSince) // (a turn's first look: its decision logged)
                    s_mode = -1;
                s_lastSince = since;
                // The decision's inputs, logged when it changes (a comparison's divergence traced to its cause)
                const int mode = able && !reach && !stand && s_held <= 30 ? 0 : attack ? 1 : 2;
                if (mode != s_mode)
                {
                    char text[160];
                    std::snprintf(text, sizeof text, "decide: at (%.1f, %.1f), nearest %.0f, AP %u, held %d: %s", x, z,
                                  best, ap, s_held, mode == 0 ? "walk" : mode == 1 ? "attack" : "end");
                    std::printf("[bofdq:bot] frame %llu, %s\n", (unsigned long long)g_frame, text);
                    s_mode = mode;
                }
                if (able && !reach && !stand && s_held <= 30)
                {
                    const float mx = x - s_lastX, mz = z - s_lastZ;
                    s_held = mx * mx + mz * mz < 1e-4f ? s_held + 1 : 0;
                    s_lastX = x, s_lastZ = z;
                    const float quarter = 0.785398163f;
                    const float a = g_yaw - std::atan2(nx - x, nz - z);
                    const float q = std::floor(a / quarter + 0.5f) * quarter;
                    g_lx.store(static_cast<uint8_t>(std::lround(128 + 127 * std::sin(q))), std::memory_order_relaxed);
                    g_ly.store(static_cast<uint8_t>(std::lround(128 - 127 * std::cos(q))), std::memory_order_relaxed);
                    g_steered = true;
                    g_buttons.store(0, std::memory_order_relaxed);
                    return;
                }
                // (Turn End's list opens over the move phase, the battle work unchanged: its End move, CIRCLE, 20
                // frames after the TRIANGLE)
                press = attack ? kPadCircle : window % 60 >= 20 ? kPadCircle : kPadTriangle;
            }
            else if (phase == 5 && step == 2 && (command <= 2 || command == 6))
                press = kPadCircle;
            else if (phase == 6)
                press = kPadCircle;
            else if (phase >= 9) // (the results, a victory's: read on, as after an enemy's turn)
                press = kPadCross;
            g_buttons.store(press && (window % 60 < 6 || (window % 60 >= 20 && window % 60 < 26)) ? press : 0,
                            std::memory_order_relaxed);
            if (std::getenv("BOFDQ_BOT_TRACE") && t % 15 == 0)
            {
                char text[120];
                std::snprintf(text, sizeof text, "seeded turn: work %02x %02x %02x %02x, since %llu, press %04x", phase,
                              command, step, ram[kBattleWork + 3], (unsigned long long)since, unsigned(press));
                log("", text);
            }
        }

        void battleInput(const uint8_t *ram, uint64_t t)
        {
            static uint32_t s_acting = 0;
            static uint64_t s_since = 0;
            static float s_lastX = 0, s_lastZ = 0;
            static int s_held = 0;
            const uint32_t acting = read32(ram, kBattleActing) & 0x1ffffffu;
            static uint64_t s_enemySince = 0;
            // BOFDQ_BOT_JITTER=N: nothing pressed for N frames after each change of the battle's phase or unit (the
            // presses later than they would be: with BOFDQ_BOT_SEED the battle must play out the same).
            static const long jitter = [] { const char *e = std::getenv("BOFDQ_BOT_JITTER"); return e ? std::atol(e) : 0L; }();
            static uint32_t s_jitterKey = ~0u;
            static uint64_t s_jitterAt = 0;
            const uint32_t jitterKey = (static_cast<uint32_t>(ram[kBattleWork]) << 24) | acting;
            if (jitterKey != s_jitterKey)
                s_jitterKey = jitterKey, s_jitterAt = t;
            // With BOFDQ_BOT_SEED, nothing pressed during an attack either (phases 7 and 8: a press there chains the next
            // attack, whose hit then depends on the frame it came in): one attack at a time, each from a settled stance.
            static const bool seeded = [] { const char *e = std::getenv("BOFDQ_BOT_SEED"); return e && *e == '1'; }();
            const bool attacking = ram[kBattleWork] == 7 || ram[kBattleWork] == 8;
            if ((jitter > 0 && t - s_jitterAt < static_cast<uint64_t>(jitter)) ||
                (seeded && attacking && acting >= kBattleParty && acting < kBattleParty + 3 * kBattlePartySize))
            {
                release();
                g_buttons.store(0, std::memory_order_relaxed);
                return;
            }
            // A notice over the battle ("Victory Conditions: Eliminate all enemies while protecting Nina.", "Return to
            // game": Nina's ward in Trinity) or a scene's message inside it ("That child is proof of the government's
            // dark deeds!") holds it at a turn's start (phase 2): over 10 s there, CROSS and START, one each 2 s (START
            // closes the notices as it closes the tutorials' screens, CROSS reads the messages on).
            static uint64_t s_startSince = ~0ull;
            if (ram[kBattleWork] > 3 || t < s_startSince)
                s_startSince = ram[kBattleWork] > 3 ? ~0ull : t;
            if (s_startSince != ~0ull && t - s_startSince > 600)
            {
                release();
                g_buttons.store(t % 120 < 6 ? kPadStart : (t % 120 >= 60 && t % 120 < 66) ? kPadCross : 0,
                                std::memory_order_relaxed);
                return;
            }
            if (acting < kBattleParty || acting >= kBattleParty + 3 * kBattlePartySize)
            {
                // An enemy's turn: nothing. The battle's end (phase 9 demo, 10 end: the results, an enemy that ran
                // away, still named the unit acting): read on with CROSS. An enemy's turn over 10 s is a scene inside
                // the battle waiting on a message (Zeno's words after Asimov, "That power.. It's too dangerous..!"):
                // CROSS each second.
                release();
                if (s_acting != 0 || s_enemySince == 0)
                    s_enemySince = t;
                const bool waiting = t - s_enemySince > 600 && !seeded;
                g_buttons.store((ram[kBattleWork] >= 9 && t % 30 < 6) || (waiting && t % 60 < 6) ? kPadCross : 0,
                                std::memory_order_relaxed);
                s_acting = 0; // (the same member's next turn: a turn of its own)
                return;
            }
            s_enemySince = 0;
            if (seeded)
            {
                const bool fresh = acting != s_acting; // (another unit's turn, or an enemy's between)
                s_acting = acting;
                seededTurn(ram, t, acting, t - s_jitterAt, fresh);
                return;
            }
            const float x = readF(ram, acting + 0x10), z = readF(ram, acting + 0x18);
            if (ram[kBattleWork] <= 3) // (a turn's start: the same member's next turn too, with no enemy's between)
                s_acting = 0;
            if (acting != s_acting)
                s_acting = acting, s_since = t, s_held = 0, s_lastX = x, s_lastZ = z;
            // The nearest live enemy; one that held a unit back (behind Nina's bed in her ward: the walk is straight
            // at it) is left for the nearest other while there is one.
            static int s_skip = -1;
            float best = 1e30f, ex = x, ez = z;
            int target = -1;
            for (int pass = 0; pass < 2 && target < 0; ++pass)
                for (uint32_t k = 0; k < kBattleEnemyCount; ++k)
                {
                    const uint32_t b = kBattleEnemies + kBattleEnemySize * k;
                    if ((ram[b] & 1) == 0 || (pass == 0 && static_cast<int>(k) == s_skip))
                        continue;
                    const float px = readF(ram, b + 0x10), pz = readF(ram, b + 0x18);
                    const float d = (px - x) * (px - x) + (pz - z) * (pz - z);
                    if (d < best)
                        best = d, ex = px, ez = pz, target = static_cast<int>(k);
                }
            const uint32_t member = read32(ram, kBattleMember) & 0x1ffffffu;
            const uint32_t ap = member ? read16(ram, member + 0x1c) : 0;
            const uint64_t age = t - s_since;
            if (t % (std::getenv("BOFDQ_BOT_TRACE_BATTLE") ? 5 : 60) == 0 && std::getenv("BOFDQ_BOT_TRACE"))
            {
                char text[240];
                std::snprintf(text, sizeof text, "battle: unit %u at (%.1f, %.1f), AP %u, enemy (%.1f, %.1f) at %.1f, held %d, age %llu, pad %04x, work %02x %02x %02x %02x %02x %02x %02x %02x",
                              (acting - kBattleParty) / kBattlePartySize, x, z, ap, ex, ez, std::sqrt(best), s_held,
                              (unsigned long long)age, unsigned(g_buttons.load()), ram[0x550ee0], ram[0x550ee1], ram[0x550ee2],
                              ram[0x550ee3], ram[0x550ee4], ram[0x550ee5], ram[0x550ee6], ram[0x550ee7]);
                log("", text);
            }
            // Within reach: 16 units (a sword's attack range and a step); Lin's gun (Save_work's third record) 40.
            const bool gunner = member == 0x765340u + 2u * 0x118u;
            const bool reach = best <= (gunner ? 1600.0f : 256.0f);
            // Nina (Save_work's second record) only ends her turns: her attacks are Magic Circles, set on free ground
            // ("Can't set Magic Circle. Space already occupied." over an enemy); Ryu and Bosch do the fighting.
            const bool caster = member == 0x765340u + 0x118u;
            // BOFDQ_BOT_STAND=1: no walk; a unit attacks what is within its reach, else ends its turn (the enemies come
            // to it): the same turns on both sides of a comparison, the walks' frames not counted.
            static const bool stand = [] { const char *e = std::getenv("BOFDQ_BOT_STAND"); return e && *e == '1'; }();
            const bool ending = (age >= 60 && (ap < 10 || caster)) || age >= 600 || (s_held > 60 && !reach) ||
                                (stand && !reach);
            if (s_held > 60 && !reach)
                s_skip = target; // (the next turns go for another)
            // A target that cannot be taken (phase 6, the select, for 2.5 s): cancelled with TRIANGLE.
            static uint64_t s_selectAt = 0;
            if (ram[kBattleWork] == 6)
                s_selectAt = s_selectAt ? s_selectAt : t;
            else
                s_selectAt = 0;
            const bool selectHeld = s_selectAt && t - s_selectAt > 150;
            // (Lin walks to 20 units: at 29.5 in Nina's ward her shot did not go off, the skill list opened and closed)
            if (!ending && !stand && best > (gunner ? 400.0f : 64.0f) && s_held <= 60)
            {
                const float mx = x - s_lastX, mz = z - s_lastZ;
                s_held = age > 30 && mx * mx + mz * mz < 1e-4f ? s_held + 1 : 0;
                s_lastX = x, s_lastZ = z;
                // Along a path through the area's walls (the field's planner), planned at the turn's start and every
                // 2 s: straight at the enemy, Ryu stood held behind Nina's bed in her ward.
                static std::vector<std::pair<float, float>> s_path;
                static size_t s_wp = 0;
                if (age == 0 || age % 120 == 0 || s_path.empty())
                {
                    const uint16_t area = read16(ram, kArea);
                    if (g_nav.area != area)
                        loadNav(ram, area);
                    s_path = plan(ram, x, z, ex, ez);
                    s_wp = 0;
                    if (s_path.empty())
                        s_path.push_back({ex, ez});
                }
                while (s_wp + 1 < s_path.size())
                {
                    const float wx = s_path[s_wp].first - x, wz = s_path[s_wp].second - z;
                    if (wx * wx + wz * wz > 9.0f)
                        break;
                    ++s_wp;
                }
                steer(std::atan2(s_path[s_wp].first - x, s_path[s_wp].second - z));
                g_buttons.store(0, std::memory_order_relaxed);
                return;
            }
            // A turn over 15 s in its move phase: the unit stands on another's place ("Cannot end move. Space already
            // occupied.", Power One's X015: its attack and its turn's end both refused): a step away from the nearest
            // enemy, half a second every 5 s.
            if (age > 900 && age % 300 < 30 && ram[kBattleWork] == 4)
            {
                steer(std::atan2(x - ex, z - ez));
                g_buttons.store(0, std::memory_order_relaxed);
                return;
            }
            release();
            // Buttons only while the move phase waits for them (the battle work's phase 4, step 2): not into an attack
            // under way or the turn's end.
            // An attack's skill list (CIRCLE opened it: phase 5, an attack command, step 2): CIRCLE picks its first
            // skill, TRIANGLE cancels it.
            const bool idle = ram[kBattleWork] == 4 && ram[kBattleWork + 2] == 2;
            const bool list = ram[kBattleWork] == 5 && ram[kBattleWork + 1] <= 2 && ram[kBattleWork + 2] == 2;
            static uint64_t s_endAt = 0;
            if (!ending)
            {
                s_endAt = 0;
                g_buttons.store(age % 30 < 6 ? (selectHeld ? kPadTriangle : kPadCircle) : 0, std::memory_order_relaxed); // (the attack, its skill, its target)
                return;
            }
            if (ram[kBattleWork] != 4)
            {
                // Out of the move phase: a skill list cancelled; an attack under way carried on (its target) until the
                // move phase is back.
                s_endAt = 0;
                g_buttons.store(age % 30 < 6 ? (list || ram[kBattleWork] == 6 ? kPadTriangle : kPadCircle) : 0,
                                std::memory_order_relaxed);
                return;
            }
            if (s_endAt == 0 || t - s_endAt >= 60)
            {
                if (!idle)
                {
                    g_buttons.store(0, std::memory_order_relaxed);
                    return;
                }
                s_endAt = t;
            }
            const uint64_t e = t - s_endAt;
            g_buttons.store(e < 6 ? kPadTriangle : e >= 20 && e < 26 ? kPadCircle : 0, std::memory_order_relaxed);
        }

        std::vector<std::pair<float, float>> g_path;
        size_t g_waypoint = 0;
        int g_replans = 0, g_heldReplans = 0;

        long argInt(const Step &s, size_t k, long fallback)
        {
            return k < s.args.size() ? std::strtol(s.args[k].c_str(), nullptr, 0) : fallback;
        }
        float argFloat(const Step &s, size_t k, float fallback)
        {
            return k < s.args.size() ? std::strtof(s.args[k].c_str(), nullptr) : fallback;
        }

        bool underControl() { return g_frame - g_lastControl <= 2; }

        void next(const char *why = "done")
        {
            release();
            log(why);
            ++g_step;
            g_begun = false;
            g_counter = 0;
        }
        void fail(const std::string &why)
        {
            release();
            if (g_step < g_steps.size() && g_steps[g_step].optional)
            {
                log("gave up, on: ", why);
                next("skipped");
                return;
            }
            log("stopped: ", why);
            g_stopped = true;
        }

        void load(const char *path)
        {
            std::ifstream in(path);
            if (!in)
            {
                std::fprintf(stderr, "[bofdq:bot] cannot read %s\n", path);
                return;
            }
            std::string text;
            int line = 0;
            while (std::getline(in, text))
            {
                ++line;
                if (const auto hash = text.find('#'); hash != std::string::npos)
                    text.resize(hash);
                std::istringstream words(text);
                Step s;
                s.line = line;
                if (!(words >> s.op))
                    continue;
                if (s.op.size() > 1 && s.op.back() == '?')
                {
                    s.op.pop_back();
                    s.optional = true;
                }
                for (std::string w; words >> w;)
                    s.args.push_back(w);
                g_steps.push_back(s);
            }
            std::printf("[bofdq:bot] %zu steps from %s\n", g_steps.size(), path);
        }

        // The exit to `to` from the area the game is in: the spawn point here of `to`'s exit back (nearest found).
        bool exitPoint(uint16_t here, uint16_t to, float &x, float &z, float &facing)
        {
            for (size_t i = 0; i < bofdq::cheats::kWarpCount; ++i)
            {
                const auto &w = bofdq::cheats::kWarps[i];
                if (w.to == here && w.from == to)
                {
                    x = w.x;
                    z = w.y;
                    facing = w.facing;
                    return true;
                }
            }
            return false;
        }
    } // namespace

    // BOFDQ_RAND_TRACE=1: every rand() call logged with its frame, its number in the frame, its caller and the value
    // (the engine's generator, Libraries::rand, as the native call: the same values; only the port override counter
    // counts the calls). Where a frame's rolls come from, to compare with PCSX2's.
    void installTraces(bozo::port::Registry &registry)
    {
        static const bool on = [] { const char *e = std::getenv("BOFDQ_RAND_TRACE"); return e && *e == '1'; }();
        if (!on)
            return;
        registry.registerFunction(0x201c50, [](uint8_t *, R5900Context *ctx, Runtime *) {
            static uint64_t s_frame = ~0ull;
            static uint32_t s_call = 0;
            if (g_frame != s_frame)
                s_frame = g_frame, s_call = 0;
            const uint64_t before = g_host ? g_host->libraries().rand.state : 0;
            const int32_t v = g_host ? g_host->libraries().rand.next() : 0;
            std::printf("[bofdq:rand] frame %llu, call %u from 0x%x, state %016llx: %d (%% 10 = %d, %% 100 = %d)\n",
                        (unsigned long long)g_frame, s_call++, ctx->r[31].uw[0], (unsigned long long)before, v, v % 10, v % 100);
            ctx->r[2].ud[0] = static_cast<uint64_t>(static_cast<int64_t>(v));
            ctx->pc = ctx->r[31].uw[0];
        });
    }

    bool start(bozo::host::FreeHost &host)
    {
        const char *script = std::getenv("BOFDQ_BOT");
        if (!script || !*script)
            return false;
        g_host = &host;
        load(script);
        host.libraries().pad.input = &g_pad;
        return true;
    }

    // The game's random numbers: newlib's rand (0x201c50), a 64-bit LCG (x * 0x5851f42d4c957f2d + 1, one step a call).
    // The engine answers rand and srand natively (Libraries::rand, the same generator): its state is the engine's, not the
    // game's _impure_ptr + 0xa8, which stays as it was. BOFDQ_BOT_RNG=1 logs, each battle frame, how many calls the frame
    // made (the steps from last frame's state, up to 4096) with the battle work's phase, command and step.
    constexpr uint32_t kGameRandom = 0x2bb1d4;
    constexpr uint32_t kMainFrameCounter = 0x2bb1dc; // (gp - 0x6d94: main's frame count, battle_init's srand seed)
    constexpr uint16_t kTouchFrameCounter = 0x1000;  // (its value at a touch, on both sides of a comparison)
    // The battle's changes (its phase or the unit acting), counted over the run as the "battle N:" lines number them, the
    // last one's key (~0u in the field) and the battles ended (the first frame back in the field). recordFrame writes
    // the changes and ends after each frame, for PCSX2's side.
    uint32_t g_battleKey = ~0u, g_battleCount = 0, g_battleEnds = 0;
    uint64_t randomState(const uint8_t *)
    {
        return g_host ? g_host->libraries().rand.state : 0;
    }
    // The vblank's wait, which vsync_wait calls at 0x124940: where a frame stops while the game runs its main loop (a
    // load's frames can stop elsewhere, pc 0 when no thread runs).
    constexpr uint32_t kVblankWait = 0x1011b0;
    void traceRandom(const uint8_t *ram, uint32_t pc)
    {
        static const bool on = [] { const char *e = std::getenv("BOFDQ_BOT_RNG"); return e && *e == '1'; }();
        static const bool seeding = [] { const char *e = std::getenv("BOFDQ_BOT_SEED"); return e && *e == '1'; }();
        if (!on && !seeding)
            return;
        static uint64_t s_last = 0;
        static int s_since = 0; // (calls since the battle's last change)
        const uint64_t now = randomState(ram);
        int calls = 0;
        for (uint64_t v = s_last; v != now && calls <= 4096; ++calls)
            v = v * 0x5851f42d4c957f2dull + 1;
        s_last = now;
        s_since += calls;
        const bool battle = (read16(ram, kGameMode) & 0xffu) == 3;
        // BOFDQ_BOT_RNG=1: the field's frames that stop away from the vblank's wait, logged with the generators' state
        // (rolls since the last pin: not 0). tools/pcsx2/pcsx2_seeded.py pins the field in the game, at vsync_wait's
        // call of that wait: the same place but for these. (X010 from its quick save: only the boot's, frames 269-512,
        // pc 0, a load with no thread running.)
        if (on && !battle && pc != kVblankWait)
        {
            uint32_t rnd;
            std::memcpy(&rnd, ram + kGameRandom, 4);
            std::printf("[bofdq:bot] frame %llu, pc %x, rand %016llx (+%d), Rnd %08x\n", (unsigned long long)g_frame, pc,
                        (unsigned long long)now, calls, rnd);
        }
        uint32_t &s_key = g_battleKey, &s_count = g_battleCount;
        // The seed: the battle's state digested (FNV-1a over the phase, the unit acting, every unit's HP and the party's
        // AP), 0 in the field: the same state the same seed on both sides, whatever frames a side's count of the
        // changes missed (PCSX2's frame detection can miss a state that lasts one frame).
        auto digest = [&] {
            uint64_t h = 0xcbf29ce484222325ull;
            auto mix = [&](uint32_t v) { h = (h ^ v) * 0x100000001b3ull; };
            mix(ram[kBattleWork]);
            mix(read32(ram, kBattleActing) & 0x1ffffffu);
            for (uint32_t k = 0; k < 4; ++k)
                if (read32(ram, 0x765340 + 0x118 * k + 0x64))
                    mix(read32(ram, 0x765340 + 0x118 * k + 0x18)), mix(read16(ram, 0x765340 + 0x118 * k + 0x1c));
            for (uint32_t k = 0; k < 20; ++k)
            {
                const uint32_t b = 0x7cf9c0 + 0x118 * k;
                if (ram[b] && read32(ram, b + 0x64))
                    mix(read32(ram, b + 0x18));
            }
            return h;
        };
        auto pin = [&](uint64_t n) {
            if (!seeding || !g_host)
                return;
            uint64_t z = 0x9e3779b97f4a7c15ull * n; // (splitmix64)
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
            g_host->libraries().rand.state = s_last = z ^ (z >> 31);
            // And the game's own generator, which the damage uses (Rnd, 0x156470: x * 5 + 1 at gp - 0x6d9c, 0x2bb1d4;
            // Rnd2 its low 31 bits): the seed's low word. (`ram` is the game's memory: written here at a frame's
            // start, as the engine's state above.)
            const uint32_t low = static_cast<uint32_t>(z);
            std::memcpy(const_cast<uint8_t *>(ram) + kGameRandom, &low, 4);
        };
        if (!battle)
        {
            if (s_key != ~0u && seeding)
            {
                // The battle's outcome, on the first frame back in the field: each member's level (+0x1e), EXP (+0x20),
                // HP and the stats a level raises (+0x64..+0x70), and the words a won battle changed besides (counts,
                // the items: found by a diff of the memory before and after one)
                std::string text = "rewards:";
                char item[96];
                for (uint32_t k = 0; k < 4; ++k)
                {
                    const uint32_t b = 0x765340 + 0x118 * k;
                    if (!read32(ram, b + 0x64))
                        continue;
                    std::snprintf(item, sizeof item, " [L%u EXP %u HP %u/%u %08x %08x %08x]", read16(ram, b + 0x1e),
                                  read32(ram, b + 0x20), read32(ram, b + 0x18), read32(ram, b + 0x64), read32(ram, b + 0x68),
                                  read32(ram, b + 0x6c), read32(ram, b + 0x70));
                    text += item;
                }
                for (uint32_t a : {0x7657b0u, 0x765c48u, 0x766570u, 0x766940u, 0x76699cu, 0x7669a0u, 0x766dfcu})
                {
                    std::snprintf(item, sizeof item, " %08x", read32(ram, a));
                    text += item;
                }
                std::printf("[bofdq:bot] frame %llu, %s\n", (unsigned long long)g_frame, text.c_str());
            }
            if (s_key != ~0u)
                ++g_battleEnds;
            s_key = ~0u;
            pin(0); // (the field too: a scene's rolls before its battle the same on both sides)
            return;
        }
        // A change of the battle's phase or of the unit acting: logged with every unit's HP (the comparison with PCSX2
        // reads these lines), and with BOFDQ_BOT_SEED=1 the generator reseeded, the same seed for the same change on
        // both sides: from there the rolls do not depend on how many frames a menu waited for its press.
        const uint32_t acting = read32(ram, kBattleActing) & 0x1ffffffu;
        const uint32_t key = (static_cast<uint32_t>(ram[kBattleWork]) << 24) | acting;
        if (key != s_key)
        {
            s_key = key;
            ++s_count;
            std::string text;
            char item[48];
            std::snprintf(item, sizeof item, "battle %u: phase %u, unit ", s_count, ram[kBattleWork]);
            text += item;
            if (acting >= kBattleParty && acting < kBattleParty + 3 * kBattlePartySize)
                std::snprintf(item, sizeof item, "p%u", (acting - kBattleParty) / kBattlePartySize);
            else if (acting >= kBattleEnemies && acting < kBattleEnemies + kBattleEnemyCount * kBattleEnemySize)
                std::snprintf(item, sizeof item, "e%u", (acting - kBattleEnemies) / kBattleEnemySize);
            else
                std::snprintf(item, sizeof item, "-");
            text += item;
            std::snprintf(item, sizeof item, ", %d calls; HP", s_since);
            text += item;
            for (uint32_t k = 0; k < 4; ++k)
                if (read32(ram, 0x765340 + 0x118 * k + 0x64))
                {
                    std::snprintf(item, sizeof item, " %u", read32(ram, 0x765340 + 0x118 * k + 0x18));
                    text += item;
                }
            text += " |";
            for (uint32_t k = 0; k < 20; ++k)
            {
                const uint32_t b = 0x7cf9c0 + 0x118 * k;
                if (ram[b] && read32(ram, b + 0x64))
                {
                    std::snprintf(item, sizeof item, " %u", read32(ram, b + 0x18));
                    text += item;
                }
            }
            std::printf("[bofdq:bot] frame %llu, %s\n", (unsigned long long)g_frame, text.c_str());
            s_since = 0;
            dumpBattle(ram, s_count);
        }
        // The seed: the same at every frame's start while the battle's state is (a roll made in the frame of a press,
        // the target's confirm, would otherwise depend on how long the menu waited).
        pin(digest());
        if (on && calls)
            std::printf("[bofdq:bot] frame %llu, rng: +%d, work %02x %02x %02x\n", (unsigned long long)g_frame,
                        std::min(calls, 4096), ram[kBattleWork], ram[kBattleWork + 1], ram[kBattleWork + 2]);
    }

    // ---- A leg replayed in PCSX2 (tools/pcsx2/pcsx2_seeded.py --replay): from the `sync` step's frame (0: the first
    // frame the load puts Ryu at his place), each frame's pad (BOFDQ_BOT_RECORD=FILE: "K BUTTONS LX LY", the pad the
    // bot set at frame K, which the game reads in frame K + 1, and the area after frame K + 1: PCSX2's side waits for
    // an area's load, whose length is the disc's) and the state after it ("watch N: ...", every frame;
    // "state N: ...", every 30th: the regions' hashes and the people's places), logged as PCSX2's side logs them. ----
    bool g_synced = false;
    uint64_t g_syncFrame = 0;
    std::FILE *g_record = nullptr;
    constexpr uint32_t kChapter = 0x7669d8;
    // (the regions hashed: the save's work (the party, the items, the story's flags and chapter), main's globals)
    constexpr uint32_t kSaveWork = 0x765340, kSaveWorkSize = 0x1cc0, kGlobals = 0x2bb000, kGlobalsSize = 0x400;
    // (main's globals the platform's alone sets, left out of their hash: the render's double buffer (its index and
    // buffers' pointers), the kernel's ids and flags, the IOP's addresses and queues, the sound effects' index and
    // channels in use, the disc's writes to VRAM and buffer (Cd_vram_w_cnt, Cd_buff_index), the loads' lengths
    // (main's frame counter System_timer, the load bar's pbar_cnt; PCSX2's disc is slower), the stick's angle
    // sv_joy_ang (a float, the PS2's rounding); and two logged apart: sv_dir (a float too), Particle_no. tools/pcsx2/pcsx2_seeded.py PLATFORM_GLOBALS.)
    constexpr std::pair<uint32_t, uint32_t> kPlatformGlobals[] = {
        {0x2bb104, 4}, {0x2bb110, 4}, {0x2bb120, 8}, {0x2bb138, 2}, {0x2bb17c, 5}, {0x2bb1b0, 4}, {0x2bb1dc, 2}, {0x2bb1e4, 12},
        {0x2bb1fc, 1}, {0x2bb200, 1}, {0x2bb224, 8}, {0x2bb2c0, 4}, {0x2bb2c8, 4}, {0x2bb2f0, 16}, {0x2bb36c, 24}};
    uint32_t fnv32(const uint8_t *p, uint32_t n)
    {
        uint32_t h = 0x811c9dc5u;
        for (uint32_t k = 0; k < n; ++k)
            h = (h ^ p[k]) * 0x01000193u;
        return h;
    }
    void recordFrame(const uint8_t *ram)
    {
        if (!g_synced)
            return;
        const uint64_t n = g_frame - g_syncFrame;
        if (g_record && n > 0)
        {
            // (and the battle's changes and ends after frame K + 1, this frame's counted: PCSX2's side keeps to them, as
            // the frames an action takes there can differ by one or two from run to run, and a walk after it would then
            // be cut short)
            const bool battle = (read16(ram, kGameMode) & 0xffu) == 3;
            const uint32_t key = (static_cast<uint32_t>(ram[kBattleWork]) << 24) | (read32(ram, kBattleActing) & 0x1ffffffu);
            const uint32_t marks = g_battleCount + g_battleEnds + (battle ? key != g_battleKey : g_battleKey != ~0u);
            std::fprintf(g_record, "%llu %u %u %u %04x %u\n", (unsigned long long)(n - 1), g_buttons.load(std::memory_order_relaxed),
                         g_lx.load(std::memory_order_relaxed), g_ly.load(std::memory_order_relaxed), read16(ram, kArea),
                         marks);
            std::fflush(g_record);
        }
        std::printf("[bofdq:bot] frame %llu, watch %llu: area %04x mode %u move %u at %08x %08x yaw %08x chapter %u\n",
                    (unsigned long long)g_frame, (unsigned long long)n, read16(ram, kArea), ram[kGameMode], ram[kPlayer + 4],
                    read32(ram, kPlayerX), read32(ram, kPlayerZ), read32(ram, kCameraYaw), ram[kChapter]);
        // BOFDQ_BOT_RECORD_DUMP=DIR:N,...: the hashed regions written at frame N (DIR/port_N.bin), then the battle's
        // (BOFDQ_BOT_DUMP's: gp's globals, the enemies, the party and the battle work, the status records, the area's
        // people), for a diff with PCSX2's (--dump DIR N ...)
        static const std::string dumpSpec = [] { const char *e = std::getenv("BOFDQ_BOT_RECORD_DUMP"); return std::string(e ? e : ""); }();
        if (const size_t colon = dumpSpec.rfind(':'); colon != std::string::npos)
        {
            std::stringstream list(dumpSpec.substr(colon + 1));
            for (std::string item; std::getline(list, item, ',');)
                if (!item.empty() && std::strtoull(item.c_str(), nullptr, 10) == n)
                {
                    std::ofstream f(dumpSpec.substr(0, colon) + "/port_" + item + ".bin", std::ios::binary);
                    f.write(reinterpret_cast<const char *>(ram + kSaveWork), kSaveWorkSize);
                    f.write(reinterpret_cast<const char *>(ram + kGlobals), kGlobalsSize);
                    for (const auto &[at, size] : {std::pair<uint32_t, uint32_t>{0x2bb000, 0x400}, {0x54f000, 0x2400},
                                                   {0x7cf9c0, 0x15e0}, {0x7f6ba0, 0x5700}})
                        f.write(reinterpret_cast<const char *>(ram + at), size);
                }
        }
        if (n % 30 == 0)
        {
            std::string text;
            char item[96];
            uint8_t globals[kGlobalsSize];
            std::memcpy(globals, ram + kGlobals, kGlobalsSize);
            for (const auto &[a, size] : kPlatformGlobals)
                std::memset(globals + (a - kGlobals), 0, size);
            std::snprintf(item, sizeof item, "save %08x globals %08x sv_dir %08x particles %u people",
                          fnv32(ram + kSaveWork, kSaveWorkSize), fnv32(globals, kGlobalsSize), read32(ram, 0x2bb224),
                          read16(ram, 0x2bb138));
            text += item;
            for (uint32_t k = 0; k < kHitoCount; ++k)
            {
                const uint32_t b = kHito + kHitoSize * k;
                if (ram[b])
                {
                    std::snprintf(item, sizeof item, " %u:%u:%08x:%08x", k, ram[b], read32(ram, b + 0x10), read32(ram, b + 0x18));
                    text += item;
                }
            }
            std::printf("[bofdq:bot] frame %llu, state %llu: %s\n", (unsigned long long)g_frame, (unsigned long long)n,
                        text.c_str());
        }
    }

    void noteControl() { g_lastControl = g_frame; }
    bool finished() { return g_finished; }

    void frame(uint8_t *ram, uint64_t frameNumber, uint32_t pc)
    {
        g_frame = frameNumber;
        recordFrame(ram); // (before the generators' pin: PCSX2's side reads the frame's state before its own)
        traceRandom(ram, pc);
        const float x = readF(ram, kPlayerX), z = readF(ram, kPlayerZ);
        g_yaw = readF(ram, kCameraYaw);
        learn(x, z);
        if (g_stopped || g_finished)
        {
            // BOFDQ_BOT_EXIT=1: the run ends 2 s after the script does (its saves written first): the route's legs
            // (tools/bot/route/run_route.sh) run each to its script's end.
            static uint64_t s_overAt = 0;
            static const bool exitWhenOver = [] { const char *e = std::getenv("BOFDQ_BOT_EXIT"); return e && *e == '1'; }();
            if (exitWhenOver)
            {
                if (s_overAt == 0)
                    s_overAt = g_frame;
                if (g_frame - s_overAt == 120)
                {
                    std::printf("[bofdq:bot] %s: the run ends\n", g_stopped ? "stopped" : "over");
                    std::fflush(stdout);
                    g_host->requestStop();
                }
            }
            return;
        }
        if (g_step >= g_steps.size())
        {
            g_finished = true;
            log("script over");
            return;
        }
        const Step &s = g_steps[g_step];
        if (!g_begun)
        {
            g_begun = true;
            g_stepStart = g_frame;
            g_touched = g_fought = false;
            g_stuck = 0;
            g_tryDir = 0;
            g_path.clear();
            g_waypoint = 0;
            g_startX = x;
            g_startZ = z;
            log("begins");
        }
        const uint64_t age = g_frame - g_stepStart;
        const uint16_t area = read16(ram, kArea);
        const uint32_t mode = read16(ram, kGameMode) & 0xffu;
        auto timedOut = [&](long limit) { return age > static_cast<uint64_t>(limit); };

        // A battle in the middle of a walk (an enemy met on the way) or of an event (the gas trap's Rangers): fought as
        // the fight step does, the step's clock stopped meanwhile.
        // playto NAME: as play, until a battle with an enemy of that name (Em_status_w's records, 0x7cf9c0, their names at
        // +0) starts: then the next step (the last battle's dbreath).
        if (s.op == "playto" && mode == 3 && !s.args.empty())
            for (uint32_t k = 0; k < 20; ++k)
            {
                const char *name = reinterpret_cast<const char *>(ram + 0x7cf9c0 + 0x118 * k);
                if (std::strncmp(name, s.args[0].c_str(), 16) == 0)
                {
                    g_inBattle = false;
                    next(("in the battle with " + s.args[0]).c_str());
                    return;
                }
            }
        if (mode == 3 && (s.op == "go" || s.op == "exit" || s.op == "talk" || s.op == "clear" || s.op == "play" ||
                          s.op == "playto"))
        {
            ++g_stepStart;
            if (!g_inBattle)
                log("a battle on the way");
            g_inBattle = true;
            battleInput(ram, g_frame);
            return;
        }
        if (g_inBattle)
        {
            g_inBattle = false;
            g_path.clear();
            g_stuck = 0; // (the battle's steering never moved the leader: not held at a door)
            g_heldReplans = 0;
            g_battleOver = g_frame; // (the battle's frames were none under control: not a screen waiting for START)
            log("the battle is over");
        }

        if (s.op == "wait")
        {
            if (timedOut(argInt(s, 0, 60)))
                next();
        }
        else if (s.op == "press")
        {
            const long hold = argInt(s, 1, 6);
            const uint16_t b = buttonOf(s.args.empty() ? "" : s.args[0]);
            g_buttons.store(static_cast<long>(age) < hold ? b : 0, std::memory_order_relaxed);
            if (static_cast<long>(age) >= 2 * hold)
                next();
        }
        else if (s.op == "stick")
        {
            // The left stick held at (LX, LY) (0..255, 128 the centre) F frames, then centred as long (a battle's
            // placement cursor, which the d-pad does not move).
            const long hold = argInt(s, 2, 20);
            const bool on = static_cast<long>(age) < hold;
            g_lx.store(static_cast<uint8_t>(on ? argInt(s, 0, 128) : 128), std::memory_order_relaxed);
            g_ly.store(static_cast<uint8_t>(on ? argInt(s, 1, 128) : 128), std::memory_order_relaxed);
            if (static_cast<long>(age) >= 2 * hold)
                next();
        }
        else if (s.op == "control")
        {
            if (underControl())
                next();
            else if (timedOut(argInt(s, 0, 6000)))
                fail("not under control");
        }
        else if (s.op == "area")
        {
            const uint16_t want = static_cast<uint16_t>(std::strtoul(s.args.empty() ? "0" : s.args[0].c_str(), nullptr, 16));
            if (area == want)
                next();
            else if (timedOut(argInt(s, 1, 6000)))
                fail("not in " + bofdq::cheats::areaName(want) + " (in " + bofdq::cheats::areaName(area) + ")");
        }
        else if (s.op == "play" || s.op == "playto")
        {
            // CROSS every 30 frames (6 held) through the event's messages, until Ryu is under control for a second (not
            // under control: CROSS again would talk again).
            // A button named after the frames (UP, DOWN) is pressed before each CROSS: a menu's answer other than its first.
            const bool to = s.op == "playto"; // (playto NAME [N]: no end on control; N frames at most, 60000)
            const uint16_t before = !to && s.args.size() > 1 ? buttonOf(s.args[1]) : 0;
            const uint64_t t = age % 30;
            // (not while the leader attacks: a dungeon's CROSS with Ryu free is the field attack, during which he is not
            // "under control" (plmove_attack does not call Pl_map_check): CROSS again would only attack again)
            const bool attacking = ram[kPlayer + 4] == kMoveAttack;
            g_buttons.store(underControl() || attacking ? 0 : t < 6 ? kPadCross : (before && t >= 14 && t < 20) ? before : 0,
                            std::memory_order_relaxed);
            g_counter = underControl() ? g_counter + 1 : 0;
            if (to)
            {
                if (age >= static_cast<uint64_t>(argInt(s, 1, 60000)))
                    fail("no battle with " + (s.args.empty() ? std::string() : s.args[0]));
            }
            else if (g_counter >= 60 && age > 60)
                next();
            else if (age >= static_cast<uint64_t>(argInt(s, 0, 12000)))
                next("time up, the event goes on"); // (the next steps wait for control themselves)
        }
        else if (s.op == "dbreath")
        {
            // The dragon's D-Breath (the last battle, Chetyre, whose defence fails only to it as the D-Counter nears 100%):
            // the battle menu's pages are not turned, they are held (btl_move_000_20: R2 held shows the special page,
            // D-Breath / D-Charge / Cooldown; L2 the items'), and a pick read while held. At the party's move phase
            // (battle work: phase 4, step 2): R2 held, half a second later CIRCLE too (D-Breath), both held N frames (the
            // breath grows while CIRCLE is held). Done after, or out of the battle.
            const uint32_t holdFor = static_cast<uint32_t>(argInt(s, 0, 1800));
            const bool battle = mode == 3;
            if (!battle && age > 120)
            {
                g_buttons.store(0, std::memory_order_relaxed);
                next("out of the battle");
                return;
            }
            // (then the target's choice, phase 6, "Select a target.": a fresh CIRCLE, held: released 20 frames first)
            static uint32_t s_selectAt = 0;
            if (g_counter == 1)
                s_selectAt = 0;
            if (g_counter > 0 && s_selectAt == 0 && ram[kBattleWork] == 6)
                s_selectAt = static_cast<uint32_t>(g_counter);
            if (g_counter > 0)
            {
                ++g_counter;
                uint16_t buttons = static_cast<uint16_t>(kPadR2 | (g_counter > 30 ? kPadCircle : 0));
                if (s_selectAt)
                    buttons = static_cast<uint32_t>(g_counter) - s_selectAt < 20 ? 0 : kPadCircle;
                g_buttons.store(buttons, std::memory_order_relaxed);
                if (g_counter % 300 == 31)
                {
                    char text[120];
                    std::snprintf(text, sizeof text, "holding: work %02x %02x %02x, D-Counter %d", ram[kBattleWork],
                                  ram[kBattleWork + 1], ram[kBattleWork + 2], static_cast<int>(read32(ram, 0x7657ac)));
                    log("", text);
                }
                if (static_cast<uint32_t>(g_counter) > holdFor + 30)
                {
                    g_buttons.store(0, std::memory_order_relaxed);
                    next("held");
                }
                return;
            }
            const bool atMenu = battle && ram[kBattleWork] == 4 && ram[kBattleWork + 2] == 2;
            g_buttons.store(0, std::memory_order_relaxed);
            if (atMenu && age > 60)
                g_counter = 1;
            if (age > 36000)
                next("time up");
        }
        else if (s.op == "sync")
        {
            // sync X Z [N]: frame 0 of a replay (recordFrame), the first frame Ryu stands at (X, Z) in an area, where a quick
            // save's load puts him; main's frame counter set as the touch sets it (the boots and loads before do not count the
            // same frames on the two sides). N frames at most (6000).
            release();
            const float x = readF(ram, kPlayerX), z = readF(ram, kPlayerZ);
            if (mode != 3 && area != 0 && area != 0xffff && std::fabs(x - argFloat(s, 0, 0)) < 0.01f && std::fabs(z - argFloat(s, 1, 0)) < 0.01f)
            {
                const uint16_t counter = kTouchFrameCounter;
                std::memcpy(ram + kMainFrameCounter, &counter, 2);
                g_synced = true;
                g_syncFrame = g_frame;
                if (const char *path = std::getenv("BOFDQ_BOT_RECORD"); path && *path)
                    g_record = std::fopen(path, "w");
                next("synced: frame 0 of the replay");
            }
            else if (timedOut(argInt(s, 2, 6000)))
            {
                char text[96];
                std::snprintf(text, sizeof text, "Ryu never stood there (at (%.2f, %.2f), area %04x)", x, z, area);
                fail(text);
            }
        }
        else if (s.op == "touch" && mode != 3 && !g_touched)
        {
            // Ryu put on enemy K (Hito_w) on the first frame he stands at (X, Z), the place a quick save's load puts
            // him: the battle begins by its contact, with no input in the field (the same frame on both sides of a
            // comparison); then as await.
            release();
            const uint32_t b = kHito + kHitoSize * static_cast<uint32_t>(argInt(s, 0, 0));
            const float x = readF(ram, kPlayerX), z = readF(ram, kPlayerZ);
            if (ram[b] == 3 && std::fabs(x - argFloat(s, 1, 0)) < 0.01f && std::fabs(z - argFloat(s, 2, 0)) < 0.01f)
            {
                // Then K:X:Z arguments: enemy K put at (X, Z) first (the enemies' wandering until then left out of a
                // comparison: PCSX2's frames during a load are not all seen)
                log("before the touch, the people:", people(ram));
                for (size_t i = 4; i < s.args.size(); ++i)
                {
                    unsigned k = 0;
                    float px = 0, pz = 0;
                    if (std::sscanf(s.args[i].c_str(), "%u:%f:%f", &k, &px, &pz) == 3 && k < kHitoCount)
                    {
                        std::memcpy(ram + kHito + kHitoSize * k + 0x10, &px, 4);
                        std::memcpy(ram + kHito + kHitoSize * k + 0x18, &pz, 4);
                    }
                }
                std::memcpy(ram + kPlayerX, ram + b + 0x10, 4);
                std::memcpy(ram + kPlayerZ, ram + b + 0x18, 4);
                // And main's frame counter (gp - 0x6d94, a u16 main adds 1 to after each vsync_wait): battle_init seeds
                // rand with it (srand), which draws each enemy's speed (bem_set_comn: rand() % 10 + 95 percent) and so
                // the turn order. It counts the frames since the boot, which the two sides' boots and loads do not
                // share (PCSX2's presses go by time); from here they count the same frames.
                const uint16_t counter = kTouchFrameCounter;
                std::memcpy(ram + kMainFrameCounter, &counter, 2);
                g_touched = true;
                dumpBattle(ram, 0);
                char text[96];
                std::snprintf(text, sizeof text, "Ryu put on enemy %d at (%.1f, %.1f)", argInt(s, 0, 0), readF(ram, b + 0x10),
                              readF(ram, b + 0x18));
                log(text);
            }
            if (timedOut(argInt(s, 3, 6000)))
                fail("Ryu never stood there");
        }
        else if (s.op == "fight" || s.op == "await" || s.op == "touch")
        {
            // In battle (mode 3): attack with CIRCLE; every 4th second end the turn (TRIANGLE). Over once out of it.
            // `await`: nothing pressed until a battle begins (an enemy that comes to Ryu: the field without any input,
            // the same on both sides of a comparison), then the same.
            const bool battle = mode == 3;
            if (battle)
            {
                g_counter = 0;
                g_fought = true;
                battleInput(ram, age);
            }
            else
            {
                release();
                if ((s.op == "fight" || g_fought) && ++g_counter > 120 && age > 180)
                    next(underControl() ? "done (under control)" : "done");
            }
            if (timedOut(argInt(s, s.op == "touch" ? 3 : 0, 6000)))
                fail("the battle did not end");
        }
        else if (s.op == "go" || s.op == "exit" || s.op == "talk" || s.op == "clear")
        {
            const bool exiting = s.op == "exit", talking = s.op == "talk", clearing = s.op == "clear";
            uint16_t to = 0;
            float tx = argFloat(s, 0, 0), tz = argFloat(s, 1, 0), across = 0;
            if (clearing)
            {
                // The nearest live enemy on the map within R of where the step began (a beaten one leaves Hito_w).
                const float range = argFloat(s, 0, 200.0f);
                float best = 1e30f;
                int left = 0;
                for (uint32_t k = 0; k < kHitoCount; ++k)
                {
                    const uint32_t b = kHito + kHitoSize * k;
                    // (kind 3 with bytes 1 and 3 0: a map object, a chest or a crate (X04A's: "0 1 0"); an enemy's byte 1
                    // is its record's index, 0 for the first: X02D's Danger Room's last one, "0 17 24", its byte 3 set)
                    if (ram[b] != 3 || (ram[b + 1] == 0 && ram[b + 3] == 0))
                        continue;
                    const float px = readF(ram, b + 0x10), pz = readF(ram, b + 0x18);
                    const float fx = px - g_startX, fz = pz - g_startZ;
                    if (fx * fx + fz * fz > range * range)
                        continue;
                    ++left;
                    const float d = (px - x) * (px - x) + (pz - z) * (pz - z);
                    if (d < best)
                        best = d, tx = px, tz = pz;
                }
                if (left == 0 && underControl())
                {
                    next("no enemy left");
                    return;
                }
                if (left != g_counter)
                {
                    char text[64];
                    std::snprintf(text, sizeof text, "%d enemies left", left);
                    log("", text);
                    g_counter = left;
                    g_path.clear();
                }
            }
            if (exiting)
            {
                to = static_cast<uint16_t>(std::strtoul(s.args.empty() ? "0" : s.args[0].c_str(), nullptr, 16));
                // Where the exit can lead: AREA, or, through a warp that is the story's choice, any area of its list
                // (X002's lift: X012, or T002 at a later chapter): the step is over in any of them.
                static std::vector<uint16_t> s_leads;
                static uint16_t s_from = 0xffff;
                if (age == 0 || (s_leads.size() <= 1 && area == s_from)) // (the area's segments load after the step's start)
                {
                    if (age == 0)
                        s_from = area;
                    s_leads = {to};
                    for (const Segment &g : g_nav.segments)
                        if ((g.kind & 0xf000u) == 0x2000u && !g.door)
                        {
                            const auto dests = warpDestinations(ram, g.kind & 0xffu);
                            if (std::find(dests.begin(), dests.end(), to) != dests.end())
                                s_leads.insert(s_leads.end(), dests.begin(), dests.end());
                        }
                }
                if (area == to || (area != s_from && std::find(s_leads.begin(), s_leads.end(), area) != s_leads.end()))
                {
                    if (area != to)
                        log("", "arrived in " + bofdq::cheats::areaName(area) + " (the story's choice)");
                    s_leads.clear();
                    next();
                    return;
                }
            }
            const long limit = argInt(s, exiting || clearing ? 1 : talking ? 2 : 3, exiting ? 3600 : clearing ? 12000 : 1800);
            if (timedOut(limit))
            {
                char text[96];
                std::snprintf(text, sizeof text, "at (%.1f, %.1f), not (%.1f, %.1f)", x, z, tx, tz);
                fail(text);
                return;
            }
            if (age % 120 == 60 || std::getenv("BOFDQ_BOT_TRACE"))
            {
                char text[200];
                std::snprintf(text, sizeof text, "at (%.1f, %.1f) for (%.1f, %.1f), waypoint %zu of %zu, %s, mode %u, camera %.2f, stick %u %u",
                              x, z, tx, tz, g_waypoint, g_path.size(), underControl() ? "under control" : "not under control",
                              mode, g_yaw, unsigned(g_lx.load()), unsigned(g_ly.load()));
                log("", text);
            }
            // (not a field attack: in a dungeon a CROSS a little short of a thing to pick up is an attack, which also
            // takes control a moment; the talk goes on after it)
            if (!underControl() && talking && g_counter > 0 && ram[kPlayer + 4] != kMoveAttack)
            {
                next(); // (the talk began: a play step reads it)
                return;
            }
            if (!underControl())
            {
                // (an event, a message, a load, a door: the stick waits, a message is read on; not while the leader
                // attacks, a field attack being CROSS outside the towns: that would only attack again)
                release();
                const bool attacking = ram[kPlayer + 4] == kMoveAttack; // (a screen over an attack, a tutorial: START below)
                uint16_t press = mode == 0 && !attacking && g_frame - g_lastControl > 30 && age % 30 < 6 ? kPadCross : 0;
                // 20 s without control and CROSS not helping: a screen closed by START (the dungeons' tutorials, in the
                // story's first chapters). Later START in a scene opens its pause ("Skip scene", which CROSS would then
                // pick: an event's gifts and flags could be lost): only before chapter 16 (LowSector; the byte at
                // 0x7669d8).
                if (mode == 0 && ram[0x7669d8] < 16 && g_frame - std::max(g_lastControl, g_battleOver) > 1200 &&
                    age % 120 >= 60 && age % 120 < 66)
                {
                    press = kPadStart;
                    if (age % 120 == 60)
                        log("no control for 20 s: START");
                }
                // The camp menu (game mode 1, game_field_status: what START in the field opens, as that rule can, a
                // message re-read with CROSS at a door keeping control away): closed with TRIANGLE, its cancel, out of
                // any of its lists. (CROSS would pick in it.)
                if (mode == 1)
                {
                    press = age % 30 < 6 ? kPadTriangle : 0;
                    if (age % 300 == 0)
                        log("in the camp menu: TRIANGLE");
                }
                g_buttons.store(press, std::memory_order_relaxed);
                return;
            }
            if (g_nav.area != area)
                loadNav(ram, area);
            const bool far = exiting && std::find(s.args.begin(), s.args.end(), "far") != s.args.end();
            if (exiting && !exitSegment(ram, to, x, z, tx, tz, across, far))
            {
                fail("no exit from " + bofdq::cheats::areaName(area) + " to " + bofdq::cheats::areaName(to));
                return;
            }
            const float radius = exiting ? 6.0f : talking ? 12.0f : argFloat(s, 2, 8.0f);
            const float dx = tx - x, dz = tz - z;
            if (talking && (g_counter > 0 || dx * dx + dz * dz <= radius * radius))
            {
                // Near: toward the one to talk to, CROSS until the talk takes control: within 6 units, or held short
                // of it (someone's body in the way). A thing on the ground is picked up only from about 5 units; a
                // CROSS from 12 is a field attack in a dungeon.
                g_counter = 1;
                steer(std::atan2(dx, dz));
                if (dx * dx + dz * dz < 25.0f)
                    release();
                const bool close = dx * dx + dz * dz < 36.0f || g_stuck > 20;
                g_buttons.store(close && (age % 20) < 4 ? kPadCross : 0, std::memory_order_relaxed);
                return;
            }
            if (clearing && dx * dx + dz * dz <= 100.0f)
            {
                // At the enemy: toward it, the field attack (a first strike) until its battle begins.
                steer(std::atan2(dx, dz));
                g_buttons.store((age % 30) < 6 ? kPadCross : 0, std::memory_order_relaxed);
                return;
            }
            if (!clearing && dx * dx + dz * dz <= radius * radius)
            {
                if (!exiting)
                {
                    next();
                    return;
                }
                // At the exit's middle: on across it (a door's CROSS on the way) until the area changes.
                steer(across);
                g_buttons.store((age % 30) < 6 ? kPadCross : 0, std::memory_order_relaxed);
                return;
            }
            // The path: planned at the start, again when held (2 s without a stride) or every 10 s.
            if (g_path.empty() || g_stuck > 120 || age % 600 == 0)
            {
                if (g_stuck > 120 && ++g_heldReplans >= 3)
                {
                    g_heldReplans = 0;
                    // Held at a door: shut (locked, or opened elsewhere); the next path goes round it.
                    for (size_t k = 0; k < g_nav.segments.size(); ++k)
                        if (isDoor(g_nav.segments[k]) && !g_nav.shut[k] && segmentDistance(g_nav.segments[k], x, z) < 12.0f)
                        {
                            g_nav.shut[k] = 1;
                            char text[96];
                            std::snprintf(text, sizeof text, "the door %04x at (%.0f, %.0f) is shut", g_nav.segments[k].kind,
                                          (g_nav.segments[k].x0 + g_nav.segments[k].x1) / 2,
                                          (g_nav.segments[k].z0 + g_nav.segments[k].z1) / 2);
                            log("", text);
                        }
                }
                g_path = plan(ram, x, z, tx, tz);
                // No way found with doors marked shut (a door held only by a battle starting at it, X033's 5101): the
                // marks forgotten, planned again.
                if (g_path.empty() && std::find(g_nav.shut.begin(), g_nav.shut.end(), 1) != g_nav.shut.end())
                {
                    std::fill(g_nav.shut.begin(), g_nav.shut.end(), 0);
                    log("", "no way with the doors found shut: tried again");
                    g_path = plan(ram, x, z, tx, tz);
                }
                g_waypoint = 0;
                g_stuck = 0;
                if (g_path.empty())
                    g_path.push_back({tx, tz}); // (no way found: straight on)
            }
            // On to the next waypoint once at this one, or once past it (the next nearer: a door's opening carried Ryu
            // past it, X035's door 5007 to T01C; turning back for it walked him through the door again, and again).
            while (g_waypoint + 1 < g_path.size())
            {
                const float wx = g_path[g_waypoint].first - x, wz = g_path[g_waypoint].second - z;
                const float nx = g_path[g_waypoint + 1].first - x, nz = g_path[g_waypoint + 1].second - z;
                if (wx * wx + wz * wz > 9.0f && nx * nx + nz * nz >= wx * wx + wz * wz)
                    break;
                ++g_waypoint;
            }
            const auto [wx, wz] = g_path[g_waypoint];
            steer(std::atan2(wx - x, wz - z));
            // (a door opens on CROSS; held a second, CROSS too: a door that is an object, a panel)
            // Held at a door (the game's "decide", CROSS, facing it opens it: Pl_decide_scr_check), or in a town held
            // anywhere (a door that is an object); a dungeon's CROSS elsewhere is an attack.
            const bool town = (area >> 12) == 1;
            bool atDoor = false;
            for (const Segment &g : g_nav.segments)
                if (isDoor(g) && segmentDistance(g, x, z) < 8.0f)
                    atDoor = true;
            // Held a second anywhere in a dungeon: the field attack too (a crate or a barrel in the way, which the
            // walls do not show, breaks).
            g_buttons.store((nearDoor(x, z) || (g_stuck > 30 && (town || atDoor)) || (!town && g_stuck > 60)) && (age % 30) < 6
                                ? kPadCross
                                : 0,
                            std::memory_order_relaxed);
        }
        else if (s.op == "npcs")
        {
            log("people:", people(ram));
            next();
        }
        else if (s.op == "items")
        {
            // Save_work's inventory (kind:id xcount), as the cheats read it at the last frame's end.
            std::string text;
            char item[80];
            for (const auto &it : bofdq::cheats::inventory())
            {
                std::snprintf(item, sizeof item, " %u:%u %s x%u", it.kind, it.id,
                              bofdq::cheats::itemName(it.kind, it.id).c_str(), it.count);
                text += item;
            }
            log("items:", text.empty() ? " none" : text);
            next();
        }
        else if (s.op == "flag")
        {
            // A story flag set or cleared (debugging: the bits at 0x766ac0, Sce_flag_chk's; flag n: word n >> 5, bit
            // n & 31). It skips whatever event sets it: for finding out what a later event needs.
            const uint32_t n = static_cast<uint32_t>(std::strtoul(s.args.empty() ? "0" : s.args[0].c_str(), nullptr, 16));
            const bool on = s.args.size() < 2 || s.args[1] == "on";
            uint32_t w = read32(ram, 0x766ac0 + 4 * (n >> 5));
            w = on ? (w | (1u << (n & 31))) : (w & ~(1u << (n & 31)));
            std::memcpy(ram + 0x766ac0 + 4 * (n >> 5), &w, 4);
            char text[48];
            std::snprintf(text, sizeof text, "story flag %x %s", n, on ? "set" : "cleared");
            log("", text);
            next();
        }
        else if (s.op == "give")
        {
            // The item cheat: N of (kind, id) into the inventory.
            bofdq::cheats::giveItem(static_cast<uint8_t>(std::strtoul(s.args.size() > 0 ? s.args[0].c_str() : "0", nullptr, 0)),
                                    static_cast<uint8_t>(std::strtoul(s.args.size() > 1 ? s.args[1].c_str() : "0", nullptr, 0)),
                                    static_cast<int>(argFloat(s, 2, 1.0f)));
            next();
        }
        else if (s.op == "warp")
        {
            if (g_counter == 0)
            {
                const std::string &arg = s.args.empty() ? std::string("0") : s.args[0];
                char *end = nullptr;
                const unsigned want = static_cast<unsigned>(std::strtoul(arg.c_str(), &end, 16));
                unsigned nth = end && *end == ':' ? static_cast<unsigned>(std::strtoul(end + 1, nullptr, 10)) : 0u;
                size_t found = bofdq::cheats::kWarpCount;
                for (size_t i = 0; i < bofdq::cheats::kWarpCount && found == bofdq::cheats::kWarpCount; ++i)
                    if (bofdq::cheats::kWarps[i].to == want && nth-- == 0)
                        found = i;
                if (found == bofdq::cheats::kWarpCount)
                {
                    fail("no destination in " + arg);
                    return;
                }
                bofdq::cheats::requestWarp(found);
                g_counter = static_cast<int>(want) + 1;
            }
            else if (area == static_cast<uint16_t>(g_counter - 1) && underControl() && age > 120)
                next();
            else if (timedOut(3000))
                fail("the warp was not made");
        }
        else if (s.op == "cheat")
        {
            const std::string name = s.args.empty() ? "" : s.args[0];
            const bool on = s.args.size() < 2 || s.args[1] == "on";
            using bofdq::cheats::Cheat;
            if (name == "hp") bofdq::cheats::setEnabled(Cheat::InfiniteHp, on);
            else if (name == "ap") bofdq::cheats::setEnabled(Cheat::InfiniteAp, on);
            else if (name == "kills") bofdq::cheats::setEnabled(Cheat::OneHitKills, on);
            else if (name == "dcounter") bofdq::cheats::setEnabled(Cheat::FreezeDCounter, on);
            else if (name == "noise") bofdq::cheats::setEnabled(Cheat::NoNoise, on);
            next();
        }
        else if (s.op == "save")
        {
            if (!s.args.empty())
            {
                // A relative path is under BOFDQ_BOT_STATES when it is set (the route's checkpoints:
                // tools/bot/route/README.md), else under the working folder.
                std::filesystem::path path(s.args[0]);
                if (path.is_relative())
                    if (const char *states = std::getenv("BOFDQ_BOT_STATES"); states && *states)
                        path = std::filesystem::path(states) / path;
                std::error_code ignored; // (the state's folder made first)
                if (!path.parent_path().empty())
                    std::filesystem::create_directories(path.parent_path(), ignored);
                g_host->requestSave(path.string());
            }
            next();
        }
        else if (s.op == "dumpcard")
        {
            // dumpcard DIR: memory card 1's files written under DIR (as --card-dir keeps them: DIR/<save>/<file>), a
            // relative DIR under BOFDQ_BOT_STATES: the card of a run without a card folder (the route's: in the save
            // states), for PCSX2 (tools/pcsx2/ps2mc.py add).
            std::filesystem::path dir(s.args.empty() ? std::string("card") : s.args[0]);
            if (dir.is_relative())
                if (const char *states = std::getenv("BOFDQ_BOT_STATES"); states && *states)
                    dir = std::filesystem::path(states) / dir;
            bozo::libs::McCard &card = g_host->libraries().mc.cards[0];
            size_t files = 0;
            std::function<void(const std::string &)> walk = [&](const std::string &d)
            {
                for (const std::string &path : card.list(d)) // (full paths)
                {
                    bozo::libs::McCard::Entry *e = card.find(path);
                    if (!e)
                        continue;
                    std::error_code ignored;
                    if (e->directory)
                    {
                        std::filesystem::create_directories(dir / path, ignored);
                        walk(path);
                    }
                    else
                    {
                        std::filesystem::create_directories((dir / path).parent_path(), ignored);
                        std::FILE *f = std::fopen((dir / path).string().c_str(), "wb");
                        if (f)
                        {
                            std::fwrite(e->data.data(), 1, e->data.size(), f);
                            std::fclose(f);
                            ++files;
                        }
                    }
                }
            };
            walk("");
            char text[64];
            std::snprintf(text, sizeof text, "%zu files", files);
            log("card written: ", text);
            next();
        }
        else if (s.op == "end")
        {
            g_finished = true;
            log("end");
        }
        else
            fail("unknown step " + s.op);
    }
} // namespace bofdq::bot
