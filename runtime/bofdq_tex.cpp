// Breath of Fire: Dragon Quarter's textures (from Onimusha_Recomp's runtime/oni_tex.cpp, the same Capcom libraries): an
// image the game uploads goes through libgraph's sceGsSetDefLoadImage(lp, dbp, dbw, psm, x, y, w, h) and
// sceGsExecLoadImage(lp, src) (Load_image), or through a GIF IMAGE transfer in a chain the game sends (runtime/bofdq_gs.cpp). Natively there is no GS memory: the port answers those two calls by keeping each upload as it was given
// (its destination block, format, rectangle and texel bytes, copied from EE memory), and a draw's TEX0 finds its texels
// and its palette by their block address. A texture is decoded to RGBA once per TEX0 and re-decoded when an upload it
// uses is replaced.
#include "bofdq_gs.h"

#include "bozo/ee/dispatcher.h"
#include "bozo/render/texture.h"
#include "bozo/state.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace bofdq::tex
{
    namespace
    {
        struct Params
        {
            uint32_t dbp = 0, dbw = 0, psm = 0, x = 0, y = 0, w = 0, h = 0;
        };
        struct Upload
        {
            Params p;
            std::vector<uint8_t> bytes;
            uint64_t generation = 0;
        };

        // Save states (bozo/state.h): the parameters and uploads as their fields.
        void io(bozo::state::Archive &a, Params &p) { bozo::state::pod(a, p); }
        void io(bozo::state::Archive &a, Upload &u) { bozo::state::fields(a, u.p, u.bytes, u.generation); }

        // The registry is the game thread's; locked so a reader on another thread stays possible.
        std::recursive_mutex g_lock;
        std::unordered_map<uint32_t, Params> g_packets; // load packet address -> its parameters
        std::map<uint32_t, Upload> g_uploads;            // by destination block (x = y = 0 uploads; others logged)
        uint64_t g_generation = 0;

        struct Cached
        {
            std::shared_ptr<bozo::render::Texture> texture;
            uint64_t pixels = 0, palette = 0, texa = 0;
        };
        std::unordered_map<uint64_t, Cached> g_cache;

        bool trace()
        {
            static const bool on = [] { const char *e = std::getenv("BOFDQ_TEX_TRACE"); return e && *e == '1'; }();
            return on;
        }

        int16_t s16(uint32_t v) { return static_cast<int16_t>(v & 0xffffu); }

        uint32_t bitsPerPixel(uint32_t psm)
        {
            switch (psm)
            {
            case 0x00: return 32; // CT32
            case 0x01: return 24; // CT24
            case 0x02: case 0x0a: return 16; // CT16, CT16S
            case 0x13: return 8;  // T8
            case 0x14: return 4;  // T4
            default: return 0;
            }
        }

        // The block address of pixel (x, y) in a buffer of `dbw` 64-pixel columns starting at `dbp`, for the 32-bit
        // formats (8 x 8-pixel blocks, 32 to a 64 x 32 page, in the GS's block order). Only block-aligned positions.
        bool blockAt(uint32_t psm, uint32_t dbw, uint32_t x, uint32_t y, uint32_t &block)
        {
            static const uint8_t order[4][8] = {{0, 1, 4, 5, 16, 17, 20, 21},
                                                {2, 3, 6, 7, 18, 19, 22, 23},
                                                {8, 9, 12, 13, 24, 25, 28, 29},
                                                {10, 11, 14, 15, 26, 27, 30, 31}};
            if ((psm != 0x00 && psm != 0x01) || x % 8 || y % 8 || !dbw)
                return false;
            const uint32_t page = (y / 32) * dbw + x / 64;
            block += page * 32 + order[(y % 32) / 8][(x % 64) / 8];
            return true;
        }

        // sceGsSetDefLoadImage(lp, dbp, dbw, dpsm, x, y, w, h): the parameters are kept for the upload.
        void setDefLoadImage(uint8_t *, R5900Context *ctx, Runtime *)
        {
            std::lock_guard<std::recursive_mutex> lock(g_lock);
            Params p;
            p.dbp = static_cast<uint32_t>(s16(ctx->r[5].uw[0])) & 0x3fffu;
            p.dbw = static_cast<uint32_t>(s16(ctx->r[6].uw[0])) & 0x3fu;
            p.psm = static_cast<uint32_t>(s16(ctx->r[7].uw[0])) & 0x3fu;
            p.x = static_cast<uint32_t>(s16(ctx->r[8].uw[0])) & 0x7ffu;
            p.y = static_cast<uint32_t>(s16(ctx->r[9].uw[0])) & 0x7ffu;
            p.w = static_cast<uint32_t>(s16(ctx->r[10].uw[0])) & 0xfffu;
            p.h = static_cast<uint32_t>(s16(ctx->r[11].uw[0])) & 0xfffu;
            g_packets[ctx->r[4].uw[0]] = p;
            ctx->r[2].ud[0] = 0;
            ctx->pc = ctx->r[31].uw[0];
        }

        // An upload kept by its destination block (Params: the transfer's BITBLTBUF / TRXPOS / TRXREG).
        void keep(const Params &p, const uint8_t *texels, uint64_t bytes)
        {
            // An upload at (x, y) of its buffer starts at another block: the palettes are packed four to a block group
            // (8 x 2 each at (0,0), (8,0), (0,8), (8,8)), and a TEX0's CBP names that block.
            // A wide 32-bit buffer filled a rectangle at a time (a movie's frame sent as macroblocks at their places): the
            // rectangles composed into one image at the buffer's first block, as the GS's memory holds them.
            if (p.psm == 0 && p.dbw >= 4 && (p.x || p.y || p.w < p.dbw * 64u))
            {
                Upload &c = g_uploads[p.dbp];
                const uint32_t width = p.dbw * 64u;
                if (c.p.psm != 0 || c.p.w != width || c.p.x || c.p.y || c.p.dbw != p.dbw)
                {
                    c.p = Params{p.dbp, p.dbw, 0, 0, 0, width, 0};
                    c.bytes.clear();
                }
                if (p.x + p.w <= width)
                {
                    if (c.p.h < p.y + p.h)
                    {
                        c.p.h = p.y + p.h;
                        c.bytes.resize(static_cast<size_t>(width) * c.p.h * 4u, 0);
                    }
                    for (uint32_t r = 0; r < p.h; ++r)
                        std::memcpy(c.bytes.data() + (static_cast<size_t>(p.y + r) * width + p.x) * 4u,
                                    texels + static_cast<size_t>(r) * p.w * 4u, static_cast<size_t>(p.w) * 4u);
                    c.generation = ++g_generation;
                }
                if (!p.x && !p.y)
                    return; // (the canvas is this block's image)
            }
            uint32_t block = p.dbp;
            const bool placed = (p.x || p.y) && blockAt(p.psm, p.dbw, p.x, p.y, block);
            if ((p.x || p.y) && !placed)
            {
                if (trace())
                    std::printf("[bofdq:tex] upload at (%u,%u) of block %#x not kept\n", p.x, p.y, p.dbp);
                return;
            }
            Upload &u = g_uploads[block];
            u.p = p;
            u.bytes.assign(texels, texels + bytes);
            u.generation = ++g_generation;
            if (trace())
                std::printf("[bofdq:tex] upload block %#x bw %u psm %#x %ux%u\n", p.dbp, p.dbw, p.psm, p.w, p.h);
        }

        // sceGsExecLoadImage(lp, src): the upload's texels, copied as they are.
        void execLoadImage(uint8_t *ram, R5900Context *ctx, Runtime *)
        {
            std::lock_guard<std::recursive_mutex> lock(g_lock);
            const auto found = g_packets.find(ctx->r[4].uw[0]);
            const uint32_t src = ctx->r[5].uw[0] & 0x1ffffffu;
            if (found != g_packets.end())
            {
                const Params &p = found->second;
                const uint32_t bpp = bitsPerPixel(p.psm);
                const uint64_t bytes = (static_cast<uint64_t>(p.w) * p.h * bpp + 7) / 8;
                if (bpp && bytes && src + bytes <= 0x2000000u)
                    keep(p, ram + src, bytes);
                else if (trace())
                    std::printf("[bofdq:tex] upload psm %#x %ux%u from %#x skipped\n", p.psm, p.w, p.h, src);
            }
            ctx->r[2].ud[0] = 0;
            ctx->pc = ctx->r[31].uw[0];
        }

        uint32_t colour32(const uint8_t *p) // GS RGBA, alpha 0x80 = opaque -> 255
        {
            const uint32_t a = std::min<uint32_t>(255u, p[3] * 2u);
            return p[0] | p[1] << 8 | p[2] << 16 | a << 24;
        }

        // TEXA (the game's last write): the alpha of 16- and 24-bit texels, TA0 / TA1 by bit 15, AEM: black is clear.
        uint64_t g_texa = 0x0000008000000080ull;

        uint32_t expand(uint32_t gsAlpha) { return std::min<uint32_t>(255u, gsAlpha * 2u); } // 0x80 = opaque

        uint32_t colour16(uint16_t v)
        {
            const uint32_t r = (v & 31u) << 3, g = (v >> 5 & 31u) << 3, b = (v >> 10 & 31u) << 3;
            const bool aem = (g_texa >> 15) & 1u;
            uint32_t a = expand(static_cast<uint32_t>((v & 0x8000u) ? (g_texa >> 32) & 0xffu : g_texa & 0xffu));
            if (aem && !(v & 0x7fffu))
                a = 0;
            return r | g << 8 | b << 16 | a << 24;
        }

        uint32_t colour24(const uint8_t *p)
        {
            const bool aem = (g_texa >> 15) & 1u;
            uint32_t a = expand(static_cast<uint32_t>(g_texa & 0xffu));
            if (aem && !(p[0] | p[1] | p[2]))
                a = 0;
            return p[0] | p[1] << 8 | p[2] << 16 | a << 24;
        }

        // A palette entry: CT32 or CT16, stored as the game uploaded it (CSM1: 16 x 16 for T8, 8 x 2 for T4).
        // ---- The GS's block layout: a texture uploaded a block at a time (the game's VRAM manager sends each 32 x 16
        // T4, 16 x 16 T8, 16 x 8 CT16 or 8 x 8 CT32 block as its own transfer, to its own block address) is put back
        // together from the blocks its TEX0 covers. ----
        struct Layout
        {
            uint32_t blockW, blockH, pageW, pageH;
            const uint8_t (*order)[8]; // [row][column] of the blocks in a page
        };
        const uint8_t kOrder32[4][8] = {{0, 1, 4, 5, 16, 17, 20, 21}, {2, 3, 6, 7, 18, 19, 22, 23},
                                        {8, 9, 12, 13, 24, 25, 28, 29}, {10, 11, 14, 15, 26, 27, 30, 31}};
        const uint8_t kOrder16[8][8] = {{0, 2, 8, 10}, {1, 3, 9, 11}, {4, 6, 12, 14}, {5, 7, 13, 15},
                                        {16, 18, 24, 26}, {17, 19, 25, 27}, {20, 22, 28, 30}, {21, 23, 29, 31}};
        bool layoutOf(uint32_t psm, Layout &l)
        {
            switch (psm)
            {
            case 0x00: case 0x01: l = {8, 8, 64, 32, kOrder32}; return true;   // CT32, CT24
            case 0x02: case 0x0a: l = {16, 8, 64, 64, kOrder16}; return true;  // CT16, CT16S
            case 0x13: l = {16, 16, 128, 64, kOrder32}; return true;           // T8
            case 0x14: l = {32, 16, 128, 128, kOrder16}; return true;          // T4
            default: return false;
            }
        }

        // The raw texel (x, y) of a buffer at block `bp`, `bw` 64-pixel columns wide, in format `psm`: from a whole
        // upload at `bp` that covers it, else from the block upload that holds it. False when nothing holds it.
        bool rawTexel(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, uint32_t &out, uint64_t &generation)
        {
            const uint32_t bpp = bitsPerPixel(psm);
            auto read = [&](const Upload &u, uint32_t ux, uint32_t uy)
            {
                const uint64_t bit = (static_cast<uint64_t>(uy) * u.p.w + ux) * bpp;
                const size_t at = static_cast<size_t>(bit / 8);
                if (at + (bpp + 7) / 8 > u.bytes.size())
                    return false;
                const uint8_t *b = u.bytes.data() + at;
                switch (bpp)
                {
                case 4: out = (bit & 4) ? b[0] >> 4 : b[0] & 15u; break;
                case 8: out = b[0]; break;
                case 16: { uint16_t v; std::memcpy(&v, b, 2); out = v; break; }
                case 24: out = b[0] | b[1] << 8 | b[2] << 16; break;
                default: std::memcpy(&out, b, 4); break;
                }
                generation = std::max(generation, u.generation);
                return true;
            };
            const auto whole = g_uploads.find(bp);
            if (whole != g_uploads.end() && whole->second.p.psm == psm && !whole->second.p.x && !whole->second.p.y &&
                x < whole->second.p.w && y < whole->second.p.h)
                return read(whole->second, x, y);
            Layout l;
            if (!layoutOf(psm, l))
                return false;
            const uint32_t pagesAcross = std::max<uint32_t>(1u, bw * 64u / l.pageW);
            const uint32_t page = (y / l.pageH) * pagesAcross + x / l.pageW;
            const uint32_t block = bp + page * 32u + l.order[(y % l.pageH) / l.blockH][(x % l.pageW) / l.blockW];
            const auto u = g_uploads.find(block);
            if (u == g_uploads.end() || u->second.p.psm != psm || u->second.p.x || u->second.p.y)
                return false;
            const uint32_t bx = x % l.blockW, by = y % l.blockH;
            if (bx >= u->second.p.w || by >= u->second.p.h)
                return false;
            return read(u->second, bx, by);
        }

        // A palette colour: the CT32 or CT16 texel (x, y) of a buffer at `cbp`, `bw` 64-pixel columns wide.
        bool paletteColour(uint32_t cpsm, uint32_t cbp, uint32_t bw, uint32_t x, uint32_t y, uint32_t &colour,
                           uint64_t &generation)
        {
            uint32_t v;
            if (!rawTexel(cpsm, cbp, bw, x, y, v, generation))
                return false;
            if (cpsm == 0x00)
            {
                uint8_t b[4];
                std::memcpy(b, &v, 4);
                colour = colour32(b);
            }
            else
                colour = colour16(static_cast<uint16_t>(v));
            return true;
        }

        // A palette entry read straight from `cbp`, CSM1 (16 entries a row, in the GS's order), entry `index` (CSA x 16 +
        // i): for a texture drawn before any CLUT load.
        bool paletteEntry(uint32_t cpsm, uint32_t cbp, uint32_t index, uint32_t &colour, uint64_t &generation)
        {
            uint32_t x, y;
            bozo::render::csm1Position(index & 0xffu, x, y);
            y += (index >> 8) * 16u; // (a CT16 palette's CSA past 15: the next 16 rows)
            return paletteColour(cpsm, cbp, 1, x, y, colour, generation);
        }

        // ---- The GS's CLUT buffer. A TEX0 (or TEX2) write whose CLD asks for it loads the palette into the buffer; the
        // indexed textures read the buffer, not memory. CSM1: a T8 load takes the 16 x 16 rectangle at CBP row by row
        // (a T8 texel v then reads the entry at its CSM1 position, bits 3 and 4 swapped); a T4 load takes the 8 x 2
        // rectangle at CBP into entries CSA x 16 on. A T4 drawn without a load (CLD 0) after a T8 load reads the T8's
        // entries CSA x 16 on: for CSA 0 the first row of the 16 x 16 palette, which the main menu's font uses (it uploads
        // a window of a long palette, 16 entries further each time, and draws with the window's first row). Each entry
        // keeps where it came from and is decoded at the draw, from the uploads. ----
        struct ClutSlot
        {
            uint32_t cbp = 0, cpsm = 0, bw = 1, x = 0, y = 0;
            bool valid = false;
        };
        ClutSlot g_clut[512]; // CT32: 256 entries (CSA 0..15), CT16: 512 (CSA 0..31)
        uint32_t g_cbp0 = 0, g_cbp1 = 0;
        uint64_t g_texclut = 0;

        uint32_t csm1Index(uint32_t v)
        {
            uint32_t x, y;
            bozo::render::csm1Position(v & 0xffu, x, y);
            return y * 16u + x;
        }

        // The palette an indexed texture reads (T8: 256 entries, T4: 16), the newest upload it came from, and a key of
        // where each entry came from.
        void palette(bool t8, uint32_t cpsm, uint32_t cbp, uint32_t csa, uint32_t *out, uint64_t &generation, uint64_t &key)
        {
            uint64_t h = 1469598103934665603ull;
            const uint32_t n = t8 ? 256u : 16u;
            for (uint32_t v = 0; v < n; ++v)
            {
                const ClutSlot &s = g_clut[t8 ? csm1Index(v) : (csa * 16u + v) & 511u];
                uint32_t c = 0;
                if (s.valid)
                {
                    h = (h ^ (s.cbp | static_cast<uint64_t>(s.cpsm) << 14 | static_cast<uint64_t>(s.bw) << 18 |
                              static_cast<uint64_t>(s.x) << 24 | static_cast<uint64_t>(s.y) << 40)) * 1099511628211ull;
                    paletteColour(s.cpsm, s.cbp, s.bw, s.x, s.y, c, generation);
                }
                else
                {
                    h = (h ^ 0xffffffffffffffffull) * 1099511628211ull;
                    paletteEntry(cpsm, cbp, csa * 16u + v, c, generation);
                }
                out[v] = c;
            }
            key = h;
        }
    } // namespace

    std::shared_ptr<const bozo::render::Texture> fromTex0(uint64_t tex0)
    {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        const uint32_t tbp = static_cast<uint32_t>(tex0 & 0x3fffu);
        const uint32_t tbw = static_cast<uint32_t>(tex0 >> 14 & 0x3fu);
        const uint32_t psm = static_cast<uint32_t>(tex0 >> 20 & 0x3fu);
        const uint32_t tw = 1u << (tex0 >> 26 & 0xfu), th = 1u << (tex0 >> 30 & 0xfu);
        const uint32_t cbp = static_cast<uint32_t>(tex0 >> 37 & 0x3fffu);
        const uint32_t cpsm = static_cast<uint32_t>(tex0 >> 51 & 0xfu) == 0 ? 0x00u : 0x02u;
        const uint32_t csa = static_cast<uint32_t>(tex0 >> 56 & 0x1fu);
        const bool indexed = psm == 0x13 || psm == 0x14;
        if (!bitsPerPixel(psm) || tw > 1024 || th > 1024)
            return nullptr;
        // The uploads it can use, by their newest generation: the texture's blocks and its palette's.
        uint64_t newest = 0;
        bool any = false;
        {
            Layout l;
            const uint32_t span = layoutOf(psm, l) ? std::max<uint32_t>(1u, (tw * th) / (l.blockW * l.blockH)) * 2u + 32u : 1u;
            for (auto it = g_uploads.lower_bound(tbp); it != g_uploads.end() && it->first < tbp + span; ++it)
                newest = std::max(newest, it->second.generation), any = true;
        }
        uint32_t pal[256] = {};
        uint64_t palGeneration = 0, palKey = 0;
        if (indexed)
        {
            palette(psm == 0x13, cpsm, cbp, csa, pal, palGeneration, palKey);
            newest = std::max(newest, palGeneration);
        }
        if (!any)
        {
            if (trace())
                std::printf("[bofdq:tex] no upload for TEX0 %016llx (block %#x)\n", (unsigned long long)tex0, tbp);
            return nullptr;
        }
        const uint64_t key = (tex0 & 0x1fffffffffffffffull) ^ palKey * 0x9e3779b97f4a7c15ull; // without CLD, with the CLUT
        Cached &cached = g_cache[key];
        if (cached.texture && cached.pixels == newest && cached.texa == g_texa)
            return cached.texture;
        auto t = std::make_shared<bozo::render::Texture>();
        t->width = tw;
        t->height = th;
        t->rgba.assign(static_cast<size_t>(tw) * th, 0);
        t->key = key ^ 0x626f665465780000ull;
        t->asset = true;
        uint64_t used = palGeneration;
        uint32_t missing = 0;
        for (uint32_t y = 0; y < th; ++y)
            for (uint32_t x = 0; x < tw; ++x)
            {
                uint32_t v, c = 0;
                if (!rawTexel(psm, tbp, tbw ? tbw : 1, x, y, v, used))
                {
                    ++missing;
                    continue;
                }
                switch (psm)
                {
                case 0x00: { uint8_t b[4]; std::memcpy(b, &v, 4); c = colour32(b); break; }
                case 0x01:
                {
                    const uint8_t b[3] = {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v >> 16)};
                    c = colour24(b);
                    break;
                }
                case 0x02: case 0x0a: c = colour16(static_cast<uint16_t>(v)); break;
                case 0x13: case 0x14: c = pal[v & 0xffu]; break;
                default: break;
                }
                t->rgba[static_cast<size_t>(y) * tw + x] = c;
            }
        static uint64_t version = 0;
        t->version = ++version;
        cached.texture = t;
        cached.pixels = newest;
        cached.texa = g_texa;
        if (trace())
            std::printf("[bofdq:tex] decoded TEX0 %016llx: %ux%u psm %#x tbw %u from block %#x, %u texels missing\n",
                        (unsigned long long)tex0, tw, th, psm, tbw, tbp, missing);
        // BOFDQ_TEX_DUMP=<folder>: every decoded texture as a PAM image (RGBA), named by its TEX0.
        if (const char *dir = std::getenv("BOFDQ_TEX_DUMP"))
        {
            char name[512];
            std::snprintf(name, sizeof name, "%s/%016llx.pam", dir, (unsigned long long)key);
            if (FILE *f = std::fopen(name, "wb"))
            {
                std::fprintf(f, "P7\nWIDTH %u\nHEIGHT %u\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", tw, th);
                std::fwrite(t->rgba.data(), 4, t->rgba.size(), f);
                std::fclose(f);
            }
        }
        return t;
    }

    void setTexa(uint64_t texa)
    {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_texa = texa;
    }

    void setTexclut(uint64_t texclut)
    {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_texclut = texclut;
    }

    bool loadClut(uint64_t tex0)
    {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        const uint32_t psm = static_cast<uint32_t>(tex0 >> 20 & 0x3fu);
        const bool t8 = psm == 0x13 || psm == 0x1b, t4 = psm == 0x14 || psm == 0x24 || psm == 0x2c;
        if (!t8 && !t4)
            return false;
        const uint32_t cbp = static_cast<uint32_t>(tex0 >> 37 & 0x3fffu);
        const uint32_t cpsm = static_cast<uint32_t>(tex0 >> 51 & 0xfu) == 0 ? 0x00u : 0x02u;
        const bool csm2 = (tex0 >> 55 & 1u) != 0;
        const uint32_t csa = static_cast<uint32_t>(tex0 >> 56 & 0x1fu);
        switch (tex0 >> 61)
        {
        case 1: break;
        case 2: g_cbp0 = cbp; break;
        case 3: g_cbp1 = cbp; break;
        case 4: if (cbp == g_cbp0) return false; g_cbp0 = cbp; break;
        case 5: if (cbp == g_cbp1) return false; g_cbp1 = cbp; break;
        default: return false; // 0: the buffer as it is
        }
        const uint32_t n = t8 ? 256u : 16u, base = t8 ? 0u : csa * 16u;
        for (uint32_t k = 0; k < n; ++k)
        {
            ClutSlot slot;
            slot.cbp = cbp;
            slot.cpsm = cpsm;
            slot.valid = true;
            if (!csm2) // CSM1: the rectangle row by row (16 x 16, or 8 x 2)
            {
                slot.x = t8 ? k % 16u : k % 8u;
                slot.y = t8 ? k / 16u : k / 8u;
            }
            else // CSM2: a line of TEXCLUT's buffer (CBW, COU x 16, COV); a T8's entry k at k's CSM1 slot
            {
                slot.bw = std::max<uint32_t>(1u, static_cast<uint32_t>(g_texclut & 0x3fu));
                slot.x = static_cast<uint32_t>(g_texclut >> 6 & 0x3fu) * 16u + k;
                slot.y = static_cast<uint32_t>(g_texclut >> 12 & 0x3ffu);
            }
            g_clut[(base + (t8 && csm2 ? csm1Index(k) : k)) & 511u] = slot;
        }
        return true;
    }

    void upload(uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg, const uint8_t *texels, size_t bytes)
    {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        Params p;
        p.dbp = static_cast<uint32_t>(bitbltbuf >> 32) & 0x3fffu;
        p.dbw = static_cast<uint32_t>(bitbltbuf >> 48) & 0x3fu;
        p.psm = static_cast<uint32_t>(bitbltbuf >> 56) & 0x3fu;
        p.x = static_cast<uint32_t>(trxpos >> 32) & 0x7ffu;
        p.y = static_cast<uint32_t>(trxpos >> 48) & 0x7ffu;
        p.w = static_cast<uint32_t>(trxreg) & 0xfffu;
        p.h = static_cast<uint32_t>(trxreg >> 32) & 0xfffu;
        const uint32_t bpp = bitsPerPixel(p.psm);
        const uint64_t need = (static_cast<uint64_t>(p.w) * p.h * bpp + 7) / 8;
        if (!bpp || !need || bytes < need)
        {
            if (trace())
                std::printf("[bofdq:tex] GIF upload psm %#x %ux%u (%zu bytes) skipped\n", p.psm, p.w, p.h, bytes);
            return;
        }
        keep(p, texels, need);
    }

    namespace
    {
        // Local-to-local destinations that hold another format than the kept image there: kept apart, by block and format.
        std::map<uint64_t, Upload> g_scratch;

        // A kept image of block `bp` in format `psm` (a whole upload at (0,0), `bw` wide), the upload's or the scratch's.
        Upload *image(uint32_t bp, uint32_t bw, uint32_t psm)
        {
            auto u = g_uploads.find(bp);
            if (u != g_uploads.end() && u->second.p.psm == psm && !u->second.p.x && !u->second.p.y && u->second.p.dbw == bw)
                return &u->second;
            auto s = g_scratch.find(uint64_t(bp) << 8 | psm);
            return s == g_scratch.end() ? nullptr : &s->second;
        }

        uint32_t texel(const Upload &u, uint32_t bpp, uint32_t x, uint32_t y)
        {
            const size_t i = static_cast<size_t>(y) * u.p.w + x;
            switch (bpp)
            {
            case 4: return (u.bytes[i / 2] >> ((i & 1) * 4)) & 0xfu;
            case 8: return u.bytes[i];
            case 16: { uint16_t v; std::memcpy(&v, &u.bytes[i * 2], 2); return v; }
            case 24: return u.bytes[i * 3] | u.bytes[i * 3 + 1] << 8 | u.bytes[i * 3 + 2] << 16;
            default: { uint32_t v; std::memcpy(&v, &u.bytes[i * 4], 4); return v; }
            }
        }

        void setTexel(Upload &u, uint32_t bpp, uint32_t x, uint32_t y, uint32_t v)
        {
            const size_t i = static_cast<size_t>(y) * u.p.w + x;
            switch (bpp)
            {
            case 4: u.bytes[i / 2] = static_cast<uint8_t>((u.bytes[i / 2] & ~(0xfu << ((i & 1) * 4))) | (v & 0xfu) << ((i & 1) * 4)); break;
            case 8: u.bytes[i] = static_cast<uint8_t>(v); break;
            case 16: { const uint16_t h = static_cast<uint16_t>(v); std::memcpy(&u.bytes[i * 2], &h, 2); break; }
            case 24: u.bytes[i * 3] = v & 0xffu; u.bytes[i * 3 + 1] = (v >> 8) & 0xffu; u.bytes[i * 3 + 2] = (v >> 16) & 0xffu; break;
            default: std::memcpy(&u.bytes[i * 4], &v, 4); break;
            }
        }
    } // namespace

    bool copyLocal(uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg)
    {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        const uint32_t sbp = static_cast<uint32_t>(bitbltbuf) & 0x3fffu, sbw = static_cast<uint32_t>(bitbltbuf >> 16) & 0x3fu,
                       spsm = static_cast<uint32_t>(bitbltbuf >> 24) & 0x3fu;
        const uint32_t dbp = static_cast<uint32_t>(bitbltbuf >> 32) & 0x3fffu, dbw = static_cast<uint32_t>(bitbltbuf >> 48) & 0x3fu,
                       dpsm = static_cast<uint32_t>(bitbltbuf >> 56) & 0x3fu;
        const uint32_t sx = static_cast<uint32_t>(trxpos) & 0x7ffu, sy = static_cast<uint32_t>(trxpos >> 16) & 0x7ffu;
        const uint32_t dx = static_cast<uint32_t>(trxpos >> 32) & 0x7ffu, dy = static_cast<uint32_t>(trxpos >> 48) & 0x7ffu;
        const uint32_t dir = static_cast<uint32_t>(trxpos >> 59) & 3u;
        const uint32_t w = static_cast<uint32_t>(trxreg) & 0xfffu, h = static_cast<uint32_t>(trxreg >> 32) & 0xfffu;
        const uint32_t bpp = bitsPerPixel(spsm);
        const Upload *src = image(sbp, sbw, spsm);
        if (!bpp || spsm != dpsm || !w || !h || !src || sx + w > src->p.w || sy + h > src->p.h)
            return false;
        Upload *dst = image(dbp, dbw, dpsm);
        if (!dst)
        {
            // A scratch image the width of the buffer, grown to the rows written.
            Upload &s = g_scratch[uint64_t(dbp) << 8 | dpsm];
            s.p = Params{dbp, dbw, dpsm, 0, 0, std::max(dbw * 64u, dx + w), 0};
            dst = &s;
        }
        const auto kept = g_uploads.find(dbp);
        const bool upload = kept != g_uploads.end() && &kept->second == dst;
        if (dx + w > dst->p.w)
            return false;
        if (dst->p.h < dy + h)
        {
            if (upload)
                return false; // (an upload is not grown; a scratch image is)
            dst->p.h = dy + h;
            dst->bytes.resize((static_cast<size_t>(dst->p.w) * dst->p.h * bpp + 7) / 8, 0);
        }
        // Row by row in the transfer's direction (TRXPOS DIR: bit 1 bottom to top, bit 0 right to left), as the GS
        // moves it: a buffer copied onto itself (rows 2.. up by 2) reads each row before it is overwritten.
        for (uint32_t r = 0; r < h; ++r)
        {
            const uint32_t y = (dir & 2u) ? h - 1u - r : r;
            for (uint32_t c = 0; c < w; ++c)
            {
                const uint32_t x = (dir & 1u) ? w - 1u - c : c;
                setTexel(*dst, bpp, dx + x, dy + y, texel(*src, bpp, sx + x, sy + y));
            }
        }
        dst->generation = ++g_generation;
        return true;
    }

    void state(bozo::state::Archive &a)
    {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        bozo::state::fields(a, g_packets, g_uploads, g_generation);
        if (a.loading())
        {
            g_cache.clear(); // decoded from the uploads it had
            for (ClutSlot &slot : g_clut)
                slot = ClutSlot{}; // (the next loads fill it again)
        }
    }

    void install(bozo::port::Registry &r)
    {
        r.registerFunction(0x101560, setDefLoadImage); // sceGsSetDefLoadImage
        r.registerFunction(0x101888, execLoadImage);   // sceGsExecLoadImage
    }
} // namespace bofdq::tex
