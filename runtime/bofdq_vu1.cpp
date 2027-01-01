// Breath of Fire: Dragon Quarter's VU1 path, natively. Ot_draw sends the frame's list to VIF1 (runtime/bofdq_gs.cpp
// reads the chain); its 3D parts are VIF codes for VU1: MPG uploads a microprogram, UNPACK writes the vertices,
// matrices and GIF tags into VU1's data memory, MSCAL / MSCNT start the program on them. Here VIF1's commands are
// followed on a VU1 state kept natively (its 16 KB data memory, the double-buffer registers, the micro memory), the
// program in micro memory is recognised by its words' hash and its translation (tools/bofdq_vu1_gen.py) run, and each
// GIF packet it kicks (XGKICK) goes to the GS reader as PATH1.
#include "bofdq_vu1.h"
#include "bofdq_gs.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <type_traits>
#include <vector>

namespace bofdq::vu1
{
    namespace
    {
        bool trace()
        {
            static const bool on = [] { const char *e = std::getenv("BOFDQ_VU1_TRACE"); return e && *e == '1'; }();
            return on;
        }

        // ---- VU1 and VIF1 ----
        struct State
        {
            alignas(16) std::array<uint8_t, 16384> mem{};    // VU1 data memory
            std::array<uint32_t, 4096> micro{};               // VU1 micro memory: 2048 pairs (lower, upper)
            uint32_t microPairs = 0;                          // the highest pair written + 1
            uint64_t microGeneration = 1;                     // bumped by every MPG
            // VIF1's registers.
            uint32_t cl = 1, wl = 1, mode = 0, mask = 0, row[4] = {}, col[4] = {};
            uint32_t base = 0, offset = 0, tops = 0, top = 0, itops = 0, itop = 0, dbf = 0;
            uint32_t pc = 0; // where the next MSCNT goes on
        } g_vu;
        R5900Context g_ctx; // VU1's registers (BozoEngine's VU operations take a context)

        // The program in micro memory, recognised by hash (cached until the next MPG).
        const Program *g_program = nullptr;
        uint64_t g_programGeneration = 0;
        std::set<uint64_t> g_reported;

        GifSink g_sink = nullptr;
        uint64_t g_calls = 0, g_kicks = 0, g_unknown = 0;

        uint64_t hashPairs(uint32_t pairs)
        {
            uint64_t h = 0xCBF29CE484222325ull;
            for (uint32_t k = 0; k < pairs * 2u && k < g_vu.micro.size(); ++k)
                for (int b = 0; b < 4; ++b)
                    h = (h ^ ((g_vu.micro[k] >> (8 * b)) & 0xffu)) * 0x100000001B3ull;
            return h;
        }

        // The micro memories seen lately (its words up to the highest written, whole) and the program each was: the game
        // sends its programs again for each model, the memory going back and forth between a few of them, each change
        // hashed again otherwise (5,000 bytes, a byte at a time, for scr00).
        struct Seen
        {
            std::vector<uint32_t> words;
            const Program *program = nullptr;
        };
        std::vector<Seen> g_seen; // the newest last

        const Program *search()
        {
            for (size_t i = 0; i < kProgramCount; ++i)
                if (kPrograms[i].pairs <= g_vu.microPairs && hashPairs(kPrograms[i].pairs) == kPrograms[i].hash)
                    return &kPrograms[i];
            return nullptr;
        }

        const Program *program()
        {
            if (g_programGeneration == g_vu.microGeneration)
                return g_program;
            g_programGeneration = g_vu.microGeneration;
            const size_t words = static_cast<size_t>(std::min<uint32_t>(g_vu.microPairs, 2048u)) * 2u;
            g_program = nullptr;
            bool found = false;
            for (size_t k = g_seen.size(); k-- > 0;)
                if (g_seen[k].words.size() == words && std::memcmp(g_seen[k].words.data(), g_vu.micro.data(), words * 4) == 0)
                {
                    g_program = g_seen[k].program;
                    found = true;
                    break;
                }
            if (!found)
            {
                g_program = search();
                if (g_seen.size() >= 8)
                    g_seen.erase(g_seen.begin());
                g_seen.push_back({std::vector<uint32_t>(g_vu.micro.begin(), g_vu.micro.begin() + words), g_program});
            }
            if (!g_program)
            {
                const uint64_t h = hashPairs(g_vu.microPairs);
                if (g_reported.insert(h).second)
                    std::fprintf(stderr, "[bofdq:vu1] micro memory not a translated program (%u pairs, hash %016llx)\n",
                                 g_vu.microPairs, (unsigned long long)h);
            }
            else if (trace())
                std::printf("[bofdq:vu1] program %s\n", g_program->name);
            return g_program;
        }

        // XGKICK: the GIF packets from the qword up to the one with EOP, through the GS reader as PATH1.
        void kick(Vu1Io &io, uint32_t qword)
        {
            ++g_kicks;
            if (!g_sink)
                return;
            uint32_t at = qword & 0x3ffu;
            for (int packets = 0; packets < 64; ++packets)
            {
                uint64_t tag[2];
                std::memcpy(tag, io.mem + at * 16u, 16);
                const uint32_t nloop = tag[0] & 0x7fff, flg = (tag[0] >> 58) & 3;
                uint32_t nreg = (tag[0] >> 60) & 15;
                if (!nreg)
                    nreg = 16;
                const uint32_t qwords = flg == 0 ? nloop * nreg : flg == 1 ? (nloop * nreg + 1) / 2 : nloop;
                for (uint32_t left = qwords + 1; left;) // (the tag and its data, in runs up to VU1 memory's end)
                {
                    const uint32_t run = std::min(left, 0x400u - at);
                    g_sink(io.mem + at * 16u, run);
                    at = (at + run) & 0x3ffu;
                    left -= run;
                }
                if ((tag[0] >> 15) & 1) // EOP
                    break;
            }
        }

        // MSCAL / MSCALF (start at imm), MSCNT (go on): TOP and ITOP latched, the double buffer flipped, the program run.
        void start(bool call, uint32_t imm)
        {
            ++g_calls;
            g_vu.top = g_vu.tops;
            g_vu.itop = g_vu.itops;
            g_vu.dbf ^= 1u;
            g_vu.tops = g_vu.base + (g_vu.dbf ? g_vu.offset : 0u);
            const Program *p = program();
            if (!p)
            {
                ++g_unknown;
                return;
            }
            Vu1Io io;
            io.mem = g_vu.mem.data();
            io.top = g_vu.top;
            io.itop = g_vu.itop;
            io.kick = kick;
            const uint32_t from = call ? (imm * 8u) & 0x3fffu : g_vu.pc;
            g_vu.pc = p->run(&g_ctx, io, from);
            if (io.fault != ~0u && g_reported.insert(0x1000000000000000ull | (uint64_t(io.fault) << 8) | (from & 0xff)).second)
                std::fprintf(stderr, "[bofdq:vu1] %s from 0x%x: no translation at 0x%x\n", p->name, from, io.fault);
            g_ctx.vi[0] = 0;
            g_ctx.vu0_vf[0].u[0] = g_ctx.vu0_vf[0].u[1] = g_ctx.vu0_vf[0].u[2] = 0;
            g_ctx.vu0_vf[0].u[3] = 0x3F800000u;
        }

        // An UNPACK with no mask and no mode, a skipping write (CL >= WL): vectors of `Fields` values of a type, widened
        // to 32 bits, the fields not given repeated as the general path does (S: one value in all four).
        template <typename T, uint32_t Fields>
        void unpackPlain(const uint32_t *data, uint32_t addr, uint32_t n, uint32_t cl, uint32_t wl)
        {
            const uint8_t *from = reinterpret_cast<const uint8_t *>(data);
            uint32_t block = addr, cycle = 0;
            for (uint32_t k = 0; k < n; ++k, from += Fields * sizeof(T))
            {
                T v[Fields];
                std::memcpy(v, from, sizeof v);
                const auto wide = [](T x) { return static_cast<int>(static_cast<std::conditional_t<std::is_signed_v<T>, int32_t, uint32_t>>(x)); };
                _mm_storeu_si128(reinterpret_cast<__m128i *>(g_vu.mem.data() + ((block + cycle) & 0x3ffu) * 16u),
                                 _mm_set_epi32(wide(v[3 % Fields]), wide(v[2 % Fields]), wide(v[1 % Fields]), wide(v[0])));
                if (++cycle == wl)
                {
                    cycle = 0;
                    block += cl;
                }
            }
        }

        // UNPACK (cmd 0x60..0x7f): num vectors written from the data at w[i], CYCLE's skipping / filling write, MODE,
        // MASK (the m bit), USN, FLG (TOPS added). Returns the words of data used.
        size_t unpack(uint32_t cmd, uint32_t num, uint32_t imm, const uint32_t *data, size_t words)
        {
            const uint32_t vn = (cmd >> 2) & 3, vl = cmd & 3;
            const bool masked = (cmd >> 4) & 1, usn = (imm >> 14) & 1;
            if (trace())
            {
                static std::set<uint64_t> seen;
                const uint64_t key = uint64_t(cmd) | uint64_t(usn) << 8 | uint64_t(g_vu.mode) << 9 | uint64_t(g_vu.cl) << 16 |
                                     uint64_t(g_vu.wl) << 24 | (masked ? uint64_t(g_vu.mask) << 32 : 0);
                if (seen.insert(key).second)
                    std::printf("[bofdq:vu1] UNPACK %02x (V%u-%u%s%s) cl %u wl %u mode %u mask %08x row %08x %08x %08x %08x\n",
                                cmd, vn + 1, vl == 3 ? 5u : 32u >> vl, usn ? " usn" : "", masked ? " masked" : "", g_vu.cl,
                                g_vu.wl, g_vu.mode, masked ? g_vu.mask : 0u, g_vu.row[0], g_vu.row[1], g_vu.row[2], g_vu.row[3]);
            }
            uint32_t addr = imm & 0x3ffu;
            if ((imm >> 15) & 1)
                addr += g_vu.tops;
            const uint32_t n = num ? num : 256u;
            // (CL 0: a filling write of nothing but fill, no data used: the game sets its models' constant colour so,
            // CL 0 WL 48 with every field masked to ROW)
            const uint32_t cl = g_vu.cl, wl = g_vu.wl ? g_vu.wl : 1u;
            const uint32_t bitsPerField = vl == 3 ? 16u : 32u >> vl; // V4-5: one 16-bit word per vector
            const uint32_t fields = vn + 1;
            const uint32_t bitsPerVector = vl == 3 ? 16u : bitsPerField * fields;
            // The data vectors: all of them in a skipping write (CL >= WL); CL of each WL in a filling one.
            uint32_t dataVectors = n;
            if (wl > cl)
                dataVectors = cl * (n / wl) + std::min(n % wl, cl);
            const size_t used = (static_cast<size_t>(bitsPerVector) * dataVectors + 31) / 32;
            // The common form (most of the frame's unpacks): 32-bit fields, no mask, no mode, a skipping write. The
            // fields copied straight, the rest repeated as the general path does.
            // V4-32 in a straight run (CL = WL): the qwords copied as they come.
            if (vn == 3 && vl == 0 && !masked && g_vu.mode == 0 && wl == cl && used <= words)
            {
                for (uint32_t k = 0; k < n;)
                {
                    const uint32_t at = (addr + k) & 0x3ffu;
                    const uint32_t run = std::min(n - k, 0x400u - at);
                    std::memcpy(g_vu.mem.data() + at * 16u, data + static_cast<size_t>(k) * 4u, run * 16u);
                    k += run;
                }
                return used;
            }
            if (vl != 3 && !masked && g_vu.mode == 0 && wl <= cl && used <= words)
            {
                const auto run = [&](auto type, auto count) { unpackPlain<decltype(type), decltype(count)::value>(data, addr, n, cl, wl); };
                const auto byFields = [&](auto type)
                {
                    switch (vn)
                    {
                    case 0: run(type, std::integral_constant<uint32_t, 1>{}); break;
                    case 1: run(type, std::integral_constant<uint32_t, 2>{}); break;
                    case 2: run(type, std::integral_constant<uint32_t, 3>{}); break;
                    default: run(type, std::integral_constant<uint32_t, 4>{}); break;
                    }
                };
                if (vl == 0)
                    byFields(uint32_t{});
                else if (vl == 1)
                    usn ? byFields(uint16_t{}) : byFields(int16_t{});
                else
                    usn ? byFields(uint8_t{}) : byFields(int8_t{});
                return used;
            }
            uint32_t vector = 0;
            auto field = [&](uint32_t index) -> uint32_t
            {
                const uint64_t bit = static_cast<uint64_t>(vector) * bitsPerVector + static_cast<uint64_t>(index) * bitsPerField;
                const size_t word = static_cast<size_t>(bit / 32);
                if (word >= words)
                    return 0;
                uint32_t v = data[word] >> (bit % 32);
                if (bitsPerField == 32)
                    return v;
                v &= (1u << bitsPerField) - 1u;
                if (!usn && (v >> (bitsPerField - 1)) & 1u)
                    v |= ~((1u << bitsPerField) - 1u);
                return v;
            };
            for (uint32_t k = 0; k < n; ++k)
            {
                const uint32_t cycle = k % wl;
                const uint32_t qword = wl <= cl ? addr + (k / wl) * cl + cycle : addr + k;
                const bool fill = wl > cl && cycle >= cl;
                uint32_t value[4] = {};
                if (!fill)
                {
                    if (vl == 3) // V4-5: RGBA 5:5:5:1 to four bytes
                    {
                        const uint32_t h = field(0) & 0xffffu;
                        value[0] = (h & 31u) << 3;
                        value[1] = ((h >> 5) & 31u) << 3;
                        value[2] = ((h >> 10) & 31u) << 3;
                        value[3] = ((h >> 15) & 1u) << 7;
                    }
                    else
                        for (uint32_t f = 0; f < 4; ++f) // S: one value in every field; V2 / V3: the fields given, the rest repeated
                            value[f] = field(vn == 0 ? 0u : f <= vn ? f : f % (vn + 1));
                    ++vector;
                }
                uint8_t *q = g_vu.mem.data() + (qword & 0x3ffu) * 16u;
                const uint32_t row = std::min(cycle, 3u);
                for (uint32_t f = 0; f < 4; ++f)
                {
                    uint32_t m = masked ? (g_vu.mask >> (2 * (row * 4 + f))) & 3u : 0u;
                    if (fill && !masked)
                        m = 1; // (a filling write's vectors with no mask: ROW)
                    if (m == 3)
                        continue; // write-protected
                    uint32_t out;
                    if (m == 1)
                        out = g_vu.row[f];
                    else if (m == 2)
                        out = g_vu.col[row];
                    else
                    {
                        out = value[f];
                        if (g_vu.mode == 1)
                            out += g_vu.row[f];
                        else if (g_vu.mode == 2)
                            out = g_vu.row[f] = out + g_vu.row[f];
                    }
                    std::memcpy(q + 4 * f, &out, 4);
                }
            }
            return used;
        }
    } // namespace

    void setGifSink(GifSink sink) { g_sink = sink; }

    size_t command(const uint32_t *w, size_t i, size_t size)
    {
        const uint32_t code = w[i++];
        const uint32_t cmd = (code >> 24) & 0x7f, num = (code >> 16) & 0xff, imm = code & 0xffff;
        if (cmd >= 0x60)
            return i + unpack(cmd, num, imm, w + i, size - i);
        switch (cmd)
        {
        case 0x01: g_vu.cl = imm & 0xff; g_vu.wl = (imm >> 8) & 0xff; if (!g_vu.wl) g_vu.wl = 256; break; // STCYCL
        case 0x02: g_vu.offset = imm & 0x3ff; g_vu.dbf = 0; g_vu.tops = g_vu.base; break;                // OFFSET
        case 0x03: g_vu.base = imm & 0x3ff; break;                                                        // BASE
        case 0x04: g_vu.itops = imm & 0x3ff; break;                                                       // ITOP
        case 0x05: g_vu.mode = imm & 3; break;                                                            // STMOD
        case 0x14: case 0x15: start(true, imm); break;                                                     // MSCAL, MSCALF
        case 0x17: start(false, 0); break;                                                                 // MSCNT
        case 0x20: if (i < size) g_vu.mask = w[i]; i += 1; break;                                         // STMASK
        case 0x30: for (int k = 0; k < 4 && i + k < size; ++k) g_vu.row[k] = w[i + k]; i += 4; break;      // STROW
        case 0x31: for (int k = 0; k < 4 && i + k < size; ++k) g_vu.col[k] = w[i + k]; i += 4; break;      // STCOL
        case 0x4a: // MPG: num pairs (0: 256) to micro address imm
        {
            const uint32_t pairs = num ? num : 256u;
            bool changed = false; // (the game sends the same program again for each model: the same words keep it)
            const uint32_t have = static_cast<uint32_t>(std::min<size_t>(pairs, size > i ? (size - i) / 2 : 0));
            for (uint32_t k = 0; k < have;) // (in runs up to micro memory's end, where the address wraps)
            {
                const uint32_t at = (imm + k) & 0x7ffu, run = std::min(have - k, 0x800u - at);
                const size_t bytes = static_cast<size_t>(run) * 8u;
                if (std::memcmp(&g_vu.micro[at * 2u], &w[i + 2u * k], bytes) != 0)
                {
                    std::memcpy(&g_vu.micro[at * 2u], &w[i + 2u * k], bytes);
                    changed = true;
                }
                k += run;
            }
            const uint32_t end = std::min<uint32_t>(2048u, imm + pairs);
            if (end > g_vu.microPairs)
            {
                g_vu.microPairs = end;
                changed = true;
            }
            if (changed)
                ++g_vu.microGeneration;
            i += static_cast<size_t>(pairs) * 2;
            break;
        }
        default: break; // NOP, MSKPATH3, MARK, FLUSHE, FLUSH, FLUSHA: nothing to wait for natively
        }
        return i;
    }

    void frameStats(uint64_t &calls, uint64_t &kicks, uint64_t &unknown)
    {
        calls = g_calls;
        kicks = g_kicks;
        unknown = g_unknown;
        g_calls = g_kicks = g_unknown = 0;
    }

    void state(bozo::state::Archive &a)
    {
        bofdq::gs::sync(); // (the drawing thread's programs run)
        bozo::state::pod(a, g_vu);
        bozo::state::pod(a, g_ctx);
        if (a.loading())
            g_programGeneration = 0;
    }
} // namespace bofdq::vu1
