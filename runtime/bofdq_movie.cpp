// Breath of Fire: Dragon Quarter's movies. The player is Sony's libmpeg sample (as Twisted Metal: Black's: read_mpeg,
// video_decode_*, audio_decode_*, video_output_buffer_*). Movie_play 0x20b5a0 starts movie_thread 0x20b510 and puts
// the calling thread to sleep until the movie ends; movie_thread sets the display up (movie_gs_init), reads and demuxes
// the PSS (native libmpeg, FFmpeg), sends its PCM to the sound driver, and vblankHandler 0x20abc0 (INTC vblank start)
// shows each decoded picture for two fields by GIF DMA, whose end interrupt (handler_endimage 0x20add0) frees its
// output buffer.
//
// Natively (as Onimusha_Recomp's oni_movie.cpp): libmpeg's picture hook keeps the decoder's last picture; vblankHandler
// runs natively: the output buffer's tags followed as the game's handler does (even field: state 2 -> 1; odd: 1 -> 0,
// the buffer freed), the picture drawn over the frame, and the game frame ended there, since the game's threads sleep
// through the movie. videoCallback returns 1 (the decoder takes the video from the demux; the game's IPU input buffer
// and its DMA are never used) and start_display turns the display on at once.
#include "bofdq_gs.h"

#include "bozo/ee/dispatcher.h"
#include "bozo/render/movie.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace bofdq::movie
{
    namespace
    {
        constexpr uint32_t kGp = 0x2c1f70;
        constexpr uint32_t kField = kGp - 0x6ca0, kDisplayOn = kGp - 0x6cac, kFrameCount = kGp - 0x6ca8,
                           kPathBusy = kGp - 0x6c9c, kImageHeld = kGp - 0x6ca4, kNoPicture = kGp - 0x6c8c;
        constexpr uint32_t kOutput = 0xca0880;   // video output buffer: +4 tags, +8 next index, +0xc count, +0x10 size
        constexpr uint32_t kTagStride = 0x4d040; // a tag: its state, then the even (+0x40) and odd (+0x26840) chains

        uint32_t read32(const uint8_t *ram, uint32_t a)
        {
            uint32_t v;
            std::memcpy(&v, ram + (a & 0x1ffffffu), 4);
            return v;
        }
        void write32(uint8_t *ram, uint32_t a, uint32_t v) { std::memcpy(ram + (a & 0x1ffffffu), &v, 4); }

        bool trace()
        {
            static const bool on = [] { const char *e = std::getenv("BOFDQ_MOVIE_TRACE"); return e && *e == '1'; }();
            return on;
        }

        std::mutex g_mutex;
        std::shared_ptr<const bozo::render::Texture> g_picture; // the decoder's last picture
        uint64_t g_shown = 0;

        void onPicture(uint32_t, uint32_t width, uint32_t height, const uint8_t *rgba)
        {
            static uint64_t version = 0;
            auto t = std::make_shared<bozo::render::Texture>();
            t->width = width;
            t->height = height;
            t->rgba.resize(static_cast<size_t>(width) * height);
            std::memcpy(t->rgba.data(), rgba, t->rgba.size() * 4);
            for (uint32_t &p : t->rgba)
                p |= 0xff000000u; // the movie is opaque
            t->key = 0x626f664d6f766965ull; // "bofMovie": one picture at a time
            t->version = ++version;
            std::lock_guard<std::mutex> lock(g_mutex);
            g_picture = std::move(t);
        }

        void releasePicture(uint8_t *ram) // video_output_buffer_dec_count(&output)
        {
            const int32_t count = static_cast<int32_t>(read32(ram, kOutput + 0xc));
            if (count > 0)
                write32(ram, kOutput + 0xc, static_cast<uint32_t>(count - 1));
        }

        // The picture over the whole frame (black around it), as the frame's last draws.
        void drawPicture()
        {
            std::shared_ptr<const bozo::render::Texture> picture;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                picture = g_picture;
            }
            const bozo::render::Screen s = bofdq::gs::screen();
            const float xs[6] = {0, 1, 0, 1, 1, 0}, ys[6] = {0, 0, 1, 0, 1, 1};
            bozo::render::Material black;
            black.textured = false;
            black.depthTest = black.depthWrite = false;
            black.blend = bozo::render::Material::Blend::Opaque;
            black.directColour = true;
            bozo::render::Vertex b[6];
            for (int i = 0; i < 6; ++i)
            {
                b[i].x = s.originX + xs[i] * s.width;
                b[i].y = s.originY + ys[i] * s.height;
                b[i].rgba = 0x80000000u;
            }
            bofdq::gs::queueDraw(black, b, 6, nullptr);
            if (!picture || !picture->width || !picture->height)
                return;
            bozo::render::Material m;
            m.textured = true;
            m.depthTest = m.depthWrite = false;
            m.blend = bozo::render::Material::Blend::Opaque;
            m.clampU = m.clampV = true;
            m.tex0 = 0x626f664d6f766965ull;
            // Centred, at its size (set_image_tag: a sprite of the picture's size from the frame's left edge, 512 wide: the
            // whole frame); the screen is 224 field lines, the picture's rows are frame lines (two to a field line).
            const float w = std::min(static_cast<float>(picture->width), s.width);
            const float h = std::min(static_cast<float>(picture->height) * 0.5f, s.height);
            const float x0 = s.originX + (s.width - w) * 0.5f, y0 = s.originY + (s.height - h) * 0.5f;
            bozo::render::Vertex v[6];
            for (int i = 0; i < 6; ++i)
            {
                v[i].x = x0 + xs[i] * w;
                v[i].y = y0 + ys[i] * h;
                v[i].u = xs[i];
                v[i].v = ys[i];
                v[i].rgba = 0x80808080u;
            }
            bofdq::gs::queueDraw(m, v, 6, picture);
        }

        // vblankHandler(cause): the game's display of the oldest decoded picture, natively (no GIF DMA, no interrupt),
        // then the frame published and ended (the game's threads sleep through the movie).
        void vblankHandler(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t field = static_cast<uint32_t>(bozo::port::vblankCount(rt) & 1u); // CSR.FIELD
            write32(ram, kField, field);
            const bool on = read32(ram, kDisplayOn) != 0;
            if (on)
            {
                write32(ram, kFrameCount, read32(ram, kFrameCount) + 1);
                write32(ram, kPathBusy, 0); // sceGsSyncPath: nothing in flight
                const int32_t count = static_cast<int32_t>(read32(ram, kOutput + 0xc));
                const int32_t size = static_cast<int32_t>(read32(ram, kOutput + 0x10));
                if (count > 0 && size > 0)
                {
                    const int32_t next = static_cast<int32_t>(read32(ram, kOutput + 0x8));
                    const uint32_t oldest = static_cast<uint32_t>(((next - count) % size + size) % size);
                    const uint32_t tag = read32(ram, kOutput + 0x4) + oldest * kTagStride;
                    const uint32_t state = read32(ram, tag);
                    if ((field == 0 && state == 2u) || (field == 1 && state == 1u))
                    {
                        if (read32(ram, kImageHeld)) // the last transfer's end (handler_endimage)
                        {
                            write32(ram, kImageHeld, 0);
                            releasePicture(ram);
                        }
                        write32(ram, tag, field == 0 ? 1u : 0u);
                        if (field == 1)
                            releasePicture(ram);
                        ++g_shown;
                    }
                }
                else
                    write32(ram, kNoPicture, read32(ram, kNoPicture) + 1);
            }
            if (trace() && g_shown % 60 == 1)
                std::printf("[bofdq:movie] vblank field %u, display %d, pictures shown %llu, buffered %u\n", field, on ? 1 : 0,
                            (unsigned long long)g_shown, read32(ram, kOutput + 0xc));
            ctx->r[2].ud[0] = 0;
            ctx->pc = ctx->r[31].uw[0];
            drawPicture();
            bofdq::gs::publish();
            bozo::port::frameEnd(rt, ctx); // last: it may defer a stop
        }

        // start_display(field): the display on once sceGsSyncV(0) answers another field than `field`; natively the
        // frames end in vblankHandler while a movie plays, so the answer would never change: on at once.
        void startDisplay(uint8_t *ram, R5900Context *ctx, Runtime *)
        {
            write32(ram, kNoPicture, 0);
            write32(ram, kDisplayOn, 1);
            write32(ram, kFrameCount, 0);
            ctx->pc = ctx->r[31].uw[0];
        }

        // end_display(): the display off; nothing more of this movie is shown.
        void endDisplay(uint8_t *ram, R5900Context *ctx, Runtime *)
        {
            write32(ram, kDisplayOn, 0);
            write32(ram, kNoPicture, 0);
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                g_picture.reset();
            }
            ctx->pc = ctx->r[31].uw[0];
        }

        // videoCallback(mp, cbstr, data): the game copies the demuxed video into its IPU input buffer; natively the
        // decoder takes the video from the stream itself: 1.
        void videoCallback(uint8_t *, R5900Context *ctx, Runtime *)
        {
            ctx->r[2].ud[0] = 1;
            ctx->pc = ctx->r[31].uw[0];
        }
    } // namespace

    void install(bozo::port::Registry &r)
    {
        bozo::render::setMoviePictureHook(onPicture);
        r.registerFunction(0x20abc0, vblankHandler);
        r.registerFunction(0x2081b0, startDisplay);
        r.registerFunction(0x208200, endDisplay);
        r.registerFunction(0x20aa90, videoCallback);
    }
} // namespace bofdq::movie
