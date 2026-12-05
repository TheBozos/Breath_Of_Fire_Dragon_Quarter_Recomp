// Breath of Fire: Dragon Quarter's memory card picture (bofdq_gs.h, bofdq::scshot). Every address is the game's own,
// named by the ELF's symbols.
//
// A save shows a 128 x 80 picture of the game as it was saved (the save and load screens'). The game takes it in two
// steps, when the camp menu opens (game_field_status) and in scex02_main:
// - START fades the field out (Fade_set(6): black_fade_out16, a full-screen tile subtracting 0x0f .. 0xff from the frame:
//   ALPHA (Cd - Cs) x FIX 0x80, the last step leaving it black). Once the fade is over (0x7fd80e clear), the field is
//   drawn one frame more without it, and Mc_scshot_buff_copy (0x2667b0) puts in that frame's list (Trans_regist) a
//   sprite drawing the frame (TEX0 from the frame buffer *0x96ddf0) into the GS memory: u 0..512, v 32..192 (the 512 x
//   224 frame's middle 160 lines) into (0, 0)-(128, 80) of a PSMCT16S buffer at the objects' texture page (0x7cd5a8,
//   Obj_vram_init's: +4 its block, +6 its width in 64s; FRAME_2 = block / 32, width, 0x0a). At X014 that is block
//   0x24c0, width 8: the characters' shared texture slot. Then Fade_set(0xf) (black_fade_in8) puts a black tile at that
//   frame's end: the frame is never shown unfaded, but the sprite read it before the tile.
// - Mc_scshot_send_to_memory (0x2616c0; subgamen_init, scex02_main), in the same frame, reads it back:
//   sceGsSetDefStoreImage(sp, that block, that width, PSMCT16S, 0, 0, 128, 80), sceGsExecStoreImage(sp, 0x1e30000),
//   sceGsSyncPath. The 0x5000 bytes at 0x1e30000 (A1B5G5R5) are the save's picture: savefile_save and newfile_create
//   checksum them (make_check_sum) and write them (mc_write) with the save, frames later.
//
// Natively the frame is the renderer's (drawn when the window presents it), not the GS memory's:
// - A native site in Mc_scshot_buff_copy (its second instruction, addiu v1,zero,0xff, done here too) arms the picture
//   (its place). Where the GS stream reaches the game's sprite (the GS reader's draw into that buffer, PSMCT16S), the
//   reader copies the frame so far into the renderer's image kImage instead (Material::fromFrame, source 0: the 3D and
//   the 2D drawn before the sprite, not the fade tile after it).
// - Mc_scshot_send_to_memory is an override doing the store-image from the texture store (runtime/bofdq_tex.cpp, the
//   GS memory as the game laid it out). With the copy still to be drawn (its frame not published yet), it is finished at
//   the frame's end (frameEnd, after the frame is published): the image read back (Renderer::readImage, BozoEngine
//   0.7.3), the sprite's rectangle averaged down to 128 x 80, in PSMCT16S as the GS writes it (the top 5 bits of each
//   colour; the alpha bit set: the frame's alpha is 0x80) put into the texture store at the sprite's place (as the GS
//   draw would leave it, for the save menu's display of it, save_plate_disp's scshot_disp), then the store-image into
//   0x1e30000. The game reads that buffer only when it saves, frames later.
//
// A picture the renderer cannot give (Renderer::readPicture before it, the next present's picture, is the faded frame:
// black, seen in a window run: every texel 0x8000 at 0x1e30000):
// - Without a window (bofdq-headless, or a window that presented nothing for a second) readImage answers false at once.
//   Left as it is, the store there holds the characters' 8-bit texels, read as 16-bit colours (noise, seen in a headless
//   run's 0x1e30000), which a PS2 never saves (its sprite always covers them first). So the picture put there is an empty
//   one (every texel 0: black, alpha bit clear): a save made without a window has no picture, the same in every run.
//   Its checksum and its load are as with one.
#include "bofdq_gs.h"

#include "bozo/ee/dispatcher.h"
#include "bozo/render/renderer.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace bofdq::scshot
{
    namespace
    {
        constexpr uint32_t kObjVram = 0x7cd5a8;    // the objects' texture page: +4 its block (s16), +6 its width / 64 (s16)
        constexpr uint32_t kPicture = 0x1e30000;   // the save's picture (Mc_scshot_send_to_memory's destination)
        constexpr uint32_t kWidth = 128, kHeight = 80;
        constexpr uint32_t kPsm = 0x0a;             // PSMCT16S
        // The sprite's source in the frame (Mc_scshot_buff_copy's UV), of the 512 x 224 screen: u 0..512, v 32..192.
        constexpr float kScreenWidth = 512.0f, kScreenHeight = 224.0f;
        constexpr float kFromX = 0.0f, kFromY = 32.0f, kFromWidth = 512.0f, kFromHeight = 160.0f;

        // The game thread's (Mc_scshot_buff_copy, the GS reader, Mc_scshot_send_to_memory and the frame's end).
        struct State
        {
            bool armed = false;       // Mc_scshot_buff_copy ran: its sprite is coming in the GS stream
            bool copied = false;      // the sprite reached: the frame copied into kImage, read at the frame's end
            bool sendPending = false; // Mc_scshot_send_to_memory waits for that read
            uint32_t block = 0, width = 0;
        };
        State g;
        // Armed and not finished yet: the drawing thread reads g while it is (the frame's end waits for it first).
        std::atomic<bool> g_open{false};

        int16_t read16(const uint8_t *ram, uint32_t a)
        {
            int16_t v;
            std::memcpy(&v, ram + a, 2);
            return v;
        }

        // The store-image: the picture's 128 x 80 PSMCT16S from the GS memory to the save's buffer.
        void storeImage(uint8_t *ram, const char *when)
        {
            const bool read = bofdq::tex::download(g.block, g.width, kPsm, 0, 0, kWidth, kHeight, ram + kPicture, kWidth * kHeight * 2u);
            if (static int told = 0; told++ < 4)
                std::printf("[bofdq:scshot] Mc_scshot_send_to_memory: %ux%u PSMCT16S from block %#x (width %u) to %#x %s%s\n", kWidth,
                            kHeight, g.block, g.width, kPicture, when, read ? "" : ": not read");
        }

        // The copy in kImage (the frame so far, at the image's size) as the sprite draws it: its rectangle of the frame
        // averaged down to 128 x 80, PSMCT16S. Empty (every texel 0) without one.
        std::vector<uint8_t> picture(bool &taken)
        {
            std::vector<uint8_t> texels(static_cast<size_t>(kWidth) * kHeight * 2u, 0);
            int w = 0, h = 0;
            std::vector<uint32_t> rgba;
            taken = bozo::render::Renderer::instance().readImage(kImage, w, h, rgba) && w > 0 && h > 0 &&
                    rgba.size() == static_cast<size_t>(w) * static_cast<size_t>(h);
            if (!taken)
                return texels;
            // BOFDQ_SCSHOT_DUMP=<file.ppm>: the image read back, whole (the frame so far at the sprite).
            if (const char *dump = std::getenv("BOFDQ_SCSHOT_DUMP"))
                if (FILE *f = std::fopen(dump, "wb"))
                {
                    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
                    for (const uint32_t c : rgba)
                    {
                        const uint8_t rgb[3] = {static_cast<uint8_t>(c), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c >> 16)};
                        std::fwrite(rgb, 1, 3, f);
                    }
                    std::fclose(f);
                    std::printf("[bofdq:scshot] the image read back (%dx%d) written to %s\n", w, h, dump);
                }
            const float sx = static_cast<float>(w) / kScreenWidth, sy = static_cast<float>(h) / kScreenHeight;
            const int x0 = static_cast<int>(kFromX * sx), y0 = static_cast<int>(kFromY * sy);
            const int rw = std::max(1, std::min(w - x0, static_cast<int>(kFromWidth * sx)));
            const int rh = std::max(1, std::min(h - y0, static_cast<int>(kFromHeight * sy)));
            for (uint32_t oy = 0; oy < kHeight; ++oy)
            {
                const int ry0 = static_cast<int>(oy) * rh / static_cast<int>(kHeight);
                const int ry1 = std::max(ry0 + 1, static_cast<int>(oy + 1) * rh / static_cast<int>(kHeight));
                for (uint32_t ox = 0; ox < kWidth; ++ox)
                {
                    const int rx0 = static_cast<int>(ox) * rw / static_cast<int>(kWidth);
                    const int rx1 = std::max(rx0 + 1, static_cast<int>(ox + 1) * rw / static_cast<int>(kWidth));
                    uint32_t sum[3] = {0, 0, 0}, n = 0;
                    for (int ry = ry0; ry < ry1; ++ry)
                        for (int rx = rx0; rx < rx1; ++rx)
                        {
                            const uint32_t c = rgba[static_cast<size_t>(y0 + ry) * static_cast<size_t>(w) + static_cast<size_t>(x0 + rx)];
                            sum[0] += c & 0xffu;
                            sum[1] += c >> 8 & 0xffu;
                            sum[2] += c >> 16 & 0xffu;
                            ++n;
                        }
                    const uint32_t r = sum[0] / n, gr = sum[1] / n, b = sum[2] / n;
                    const uint16_t v = static_cast<uint16_t>(r >> 3 | (gr >> 3) << 5 | (b >> 3) << 10 | 0x8000u);
                    texels[(static_cast<size_t>(oy) * kWidth + ox) * 2] = static_cast<uint8_t>(v);
                    texels[(static_cast<size_t>(oy) * kWidth + ox) * 2 + 1] = static_cast<uint8_t>(v >> 8);
                }
            }
            return texels;
        }

        // Mc_scshot_send_to_memory(): the store-image now, or at the frame's end when the copy is still to be drawn
        // (FlushCache and sceGsSyncPath have nothing more to do natively).
        void sendToMemory(uint8_t *ram, R5900Context *ctx, Runtime *)
        {
            bofdq::gs::sync();
            if (g.copied || g.armed)
                g.sendPending = true;
            else
            {
                g.block = static_cast<uint32_t>(read16(ram, kObjVram + 4)) & 0x3fffu;
                g.width = static_cast<uint32_t>(read16(ram, kObjVram + 6)) & 0x3fu;
                storeImage(ram, "(now)");
            }
            ctx->r[2].ud[0] = 0;
            ctx->pc = ctx->r[31].uw[0];
        }
    } // namespace

    void arm(uint8_t *ram)
    {
        bofdq::gs::sync();
        g_open = true;
        g.armed = true;
        g.block = static_cast<uint32_t>(read16(ram, kObjVram + 4)) & 0x3fffu;
        g.width = static_cast<uint32_t>(read16(ram, kObjVram + 6)) & 0x3fu;
    }

    bool drawn(uint64_t frame)
    {
        const uint32_t fbp = static_cast<uint32_t>(frame) & 0x1ffu, psm = static_cast<uint32_t>(frame >> 24) & 0x3fu;
        if (!g.armed || psm != kPsm || fbp * 32u != g.block)
            return false;
        g.armed = false;
        g.copied = true;
        return true;
    }

    void frameEnd(uint8_t *ram)
    {
        if (!g_open)
            return;
        bofdq::gs::sync(); // (the frame published: the sprite's draw seen or not)
        if (!g.armed && !g.copied && !g.sendPending)
            g_open = false;
        // The sprite's draw never seen while the store-image waits for it: no picture.
        const bool lost = !g.copied && g.armed && g.sendPending;
        if (!g.copied && !lost)
            return;
        bool taken = false;
        const std::vector<uint8_t> texels = g.copied ? picture(taken) : std::vector<uint8_t>(kWidth * kHeight * 2u, 0);
        g.copied = g.armed = false;
        const uint64_t bitbltbuf = static_cast<uint64_t>(g.block) << 32 | static_cast<uint64_t>(g.width) << 48 | uint64_t{kPsm} << 56;
        bofdq::tex::upload(bitbltbuf, 0, uint64_t{kWidth} | uint64_t{kHeight} << 32, texels.data(), texels.size());
        if (static int told = 0; told++ < 4)
            std::printf("[bofdq:scshot] the picture at block %#x (width %u): %s\n", g.block, g.width,
                        taken  ? "the frame so far, read back from the renderer's image"
                        : lost ? "its draw was not seen: an empty one"
                               : "no image (nothing presents): an empty one");
        if (g.sendPending)
        {
            g.sendPending = false;
            storeImage(ram, "(at its frame's end)");
        }
    }

    void install(bozo::port::Registry &registry) { registry.registerFunction(0x2616c0, sendToMemory); /* Mc_scshot_send_to_memory */ }
} // namespace bofdq::scshot
