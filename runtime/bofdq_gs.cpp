// Breath of Fire: Dragon Quarter's drawing, read natively from what the game sends.
//
// The game builds its frame as GS packets in a double-buffered DMA list (Ot_draw: the ordering table at 0x8dda80 +
// 0x8000 * buffer, the 2D layers Trans_set appends, Moji's text, the fades) and sends it with sceDmaSend to VIF1
// (dma channel table 0x96da80, [1]); gif_dma_reset sends a short GIF chain first. There is no GS, VIF or DMA here:
// sceDmaSend is overridden, the chain is walked in EE memory (the VIF codes in the tags' upper words, DIRECT packets,
// UNPACK / MPG data stepped over), the GIF packets' register writes are followed as the GS would (PRIM, RGBAQ, ST, UV,
// XYZ, TEX0, ALPHA, TEST, ...) and each primitive becomes a native renderer draw. The texture uploads (IMAGE transfers
// and libgraph's load images) are kept by runtime/bofdq_tex.cpp. sceGsSyncV (vsync_wait, the end of main's loop)
// publishes the frame. VU1's commands and programs are runtime/bofdq_vu1.cpp's; the packets they kick come back as PATH1.
#include "bofdq_gs.h"
#include "bofdq_vu1.h"

#include "bozo/app/profiler.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/hash.h"
#include "bozo/render/renderer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace bofdq::gs
{
    void publishFrame(float view = 0.0f); // (the frame's draws to the renderer, on whichever thread reads the drawing;
                                          // view: the shape its 3D's view was widened to, 0 for 4:3)

    namespace
    {
        using bozo::render::Material;
        using bozo::render::Vertex;

        constexpr uint32_t kSceDmaSend = 0x102af8;
        constexpr uint32_t kSceGsSyncV = 0x1011b0;
        constexpr uint32_t kVif1Channel = 0x10009000; // sceDmaGetChan(1)
        constexpr uint32_t kGifChannel = 0x1000a000;  // sceDmaGetChan(2)

        int trace()
        {
            static const int level = [] { const char *e = std::getenv("BOFDQ_GS_TRACE"); return e ? std::atoi(e) : 0; }();
            return level;
        }

        // BOFDQ_GS_PIXEL_CORNER=0: the pixel corner's half-pixel move and the sprites' texel rectangles left out (holdToSprite),
        // for comparing.
        bool pixelCorner()
        {
            static const bool on = [] { const char *e = std::getenv("BOFDQ_GS_PIXEL_CORNER"); return !e || std::atoi(e) != 0; }();
            return on;
        }

        // ---- The drawing thread ----
        // Reading the frame's packets (VU1's programs, the GS registers, the uploads, the publish) is most of a 3D frame's
        // time on the game thread: about 2,000 VU1 programs and 21,500 triangles a frame in the opening's town, 14 ms of
        // the 16.7 (docs/RECOMP_NOTES.md, "The drawing thread"). The game sends its whole list in one sceDmaSend near
        // the frame's start, and nothing the packets do comes back to the game: the chains are copied out of EE memory
        // where the game sends them and read on a thread of their own, the frame's publish queued behind them, while the
        // game goes on with its next frame. What reads the drawing's state from the game thread (the memory card's
        // picture, the movies, the save states, libgraph's load images) waits for the thread first (sync()). The game
        // runs at most one frame ahead of it. VU1's programs, over half of that time, run on a thread before it: every job
        // goes through that one first, in order; it runs the VIF1 chains' codes and passes on the GIF streams that come of
        // them (Stream), the other jobs as they are. BOFDQ_GS_THREAD=0 / 1 / 2: off / one thread / the two (default: the two
        // with a window, one on a processor of under four threads, off without a window: the headless runs' frame records
        // and captures stay where they were).
        struct Worker
        {
            std::mutex m;
            std::condition_variable wake, done;
            std::deque<std::function<void()>> jobs;
            bool busy = false;
            uint64_t published = 0, posted = 0; // the frames published by the thread, the publishes queued
            std::vector<std::vector<uint32_t>> spare; // the chains' buffers, kept for the next ones
        };
        Worker *g_worker = nullptr;  // the drawing's
        Worker *g_programs = nullptr; // VU1's programs', before it (none: the drawing thread runs them)
        thread_local bool t_onWorker = false;

        int threadsDefault()
        {
#ifdef BOFDQ_WITH_WINDOW
            const unsigned cores = std::thread::hardware_concurrency(); // (0: not known)
            int threads = cores != 0 && cores < 4 ? 1 : 2;
#else
            int threads = 0;
#endif
            if (const char *e = std::getenv("BOFDQ_GS_THREAD"))
                threads = std::atoi(e);
            return threads;
        }

        void workerLoop(Worker *w, const char *name)
        {
            t_onWorker = true;
            bozo::app::profiler::registerThread(name); // (PS2X_PROFILE, the settings' Profiler tab)
            std::unique_lock<std::mutex> lock(w->m);
            for (;;)
            {
                w->wake.wait(lock, [&] { return !w->jobs.empty(); });
                std::function<void()> job = std::move(w->jobs.front());
                w->jobs.pop_front();
                w->busy = true;
                lock.unlock();
                try
                {
                    job();
                }
                catch (const std::exception &e)
                {
                    std::fprintf(stderr, "[bofdq:gs] %s thread: %s\n", name, e.what());
                }
                job = nullptr; // (its buffers released or kept before the waiters go on)
                lock.lock();
                w->busy = false;
                w->done.notify_all();
            }
        }

        void startWorker()
        {
            const int threads = threadsDefault();
            if (g_worker || threads <= 0)
                return;
            g_worker = new Worker; // (never freed: the threads live as long as the process)
            std::thread(workerLoop, g_worker, "drawing").detach();
            if (threads >= 2)
            {
                g_programs = new Worker;
                std::thread(workerLoop, g_programs, "VU1").detach();
            }
            std::atexit([] { sync(); });
        }

        void give(Worker *w, std::function<void()> job)
        {
            std::lock_guard<std::mutex> lock(w->m);
            w->jobs.push_back(std::move(job));
            w->wake.notify_one();
        }

        // The job on the drawing thread (queued after the others), or done now without one.
        void postJob(std::function<void()> job)
        {
            if (!g_worker || t_onWorker)
                job();
            else if (g_programs)
                give(g_programs, [job = std::move(job)]() mutable { give(g_worker, std::move(job)); });
            else
                give(g_worker, std::move(job));
        }

        std::vector<uint32_t> takeBuffer()
        {
            if (g_worker)
            {
                std::lock_guard<std::mutex> lock(g_worker->m);
                if (!g_worker->spare.empty())
                {
                    std::vector<uint32_t> v = std::move(g_worker->spare.back());
                    g_worker->spare.pop_back();
                    v.clear();
                    return v;
                }
            }
            return {};
        }
        void giveBuffer(std::vector<uint32_t> &&v)
        {
            if (!g_worker)
                return;
            std::lock_guard<std::mutex> lock(g_worker->m);
            if (g_worker->spare.size() < 4)
                g_worker->spare.push_back(std::move(v));
        }

        // The shadows' buffer: FBP 0xc8 (block 0x1900), the renderer's auxiliary image 1.
        constexpr uint32_t kShadowPage = 0xc8;
        constexpr uint8_t kShadowImage = 1;
        // The picture shown last, at the GS's size (the battles' entry reads it back each frame: Gs::shown).
        constexpr uint8_t kShownImage = 3;
        // XYOFFSET as the draw environment sets it (sceGsPutDrawEnv: native, not read): the 512 x 224 frame's origin,
        // (2048 - 256, 2048 - 112).
        constexpr uint64_t kFrameXyoffset = static_cast<uint64_t>(1792 * 16) | static_cast<uint64_t>(1936 * 16) << 32;

        // A place of the 2D (bofdq_gs.h): Marker's point with it, in the frame's pixels.
        struct Placed
        {
            Place place = Place::None;
            int16_t x = 0;
            bool operator==(const Placed &o) const { return place == o.place && x == o.x; }
        };
        // The packet buffers' marked parts [start, end), in the order they were written (the game thread's).
        struct PlaceMark { uint32_t start, end; Placed placed; };
        std::vector<PlaceMark> g_places;
        PlaceMark g_openPlace[2] = {}; // by the buffer (kPacketPointers)
        // The pointer to the packet buffer being written, two buffers in turn: Prim_buff_get's (gp - 0x6d88), and the
        // one the 3D and the map of the areas write to (gp - 0x6d8c), just before it.
        constexpr uint32_t kPacketPointers[2] = {0x2c1f70 - 0x6d88, 0x2c1f70 - 0x6d8c};
        constexpr uint32_t kPacketBuffers = 0x8ada80, kPacketBuffer = 0x18000;
        constexpr uint32_t kSceneBuffers = 0x7fda80, kSceneBuffer = 0x58000;
        // A chain's words from here on are this place's.
        struct PlaceCut { size_t word; Placed placed; };

        struct GsVertex
        {
            float x, y, z, s, t, q, u, v, fog; // (fog: F / 255)
            uint32_t rgba;
        };

        struct Gs
        {
            uint64_t prim = 0;
            uint64_t tex0[2] = {}, tex1[2] = {}, clamp[2] = {}, alpha[2] = {}, test[2] = {}, frame[2] = {};
            // ZBUF as the draw environment sets it (Set_triple_buff: sceGsSetDefDrawEnv and sceGsSetDefDrawEnv2 with the
            // same arguments, sent by sceGsPutDrawEnv, native, not read): both contexts' Z at block 0xa8, the scene's.
            // The game's packets set ZBUF_1 again; ZBUF_2 they never do (the shadows' and the move range's passes into
            // the shadows' buffer, context 2, test the scene's depth with it).
            uint64_t zbuf[2] = {0xa8, 0xa8};
            // XYOFFSET as the game's packets last set it (from the draw environment's)
            uint64_t xyoffset[2] = {kFrameXyoffset, kFrameXyoffset};
            uint64_t scissor[2] = {0x01bf0000027f0000ull, 0x01bf0000027f0000ull};
            uint64_t fogcol = 0, texa = 0, prmodecont = 1, prmode = 0;
            uint32_t colclamp = 1; // COLCLAMP: 1 clamps the blend to 0..255, 0 keeps its low 8 bits
            bool fadeStep = false; // the open batch is the battles' entry's fade, drawn as the GS's step (openBatch)
            uint64_t bitbltbuf = 0, trxpos = 0, trxreg = 0;
            std::vector<uint8_t> image;
            bool imaging = false;
            // An IMAGE packet ended before TRXREG's rectangle was whole (the save screen's pictures: 128 x 112 asked, 80
            // rows sent): the rows received are kept before anything can read them (imageCut).
            bool imageShort = false;
            // The shadows' page (block 0x1900) was last written by a draw into it (the renderer's image 1), not by an
            // upload (the save screen puts the saves' pictures there): what a TEX0 at that block samples.
            bool shadowDrawn = true;
            uint32_t rgba = 0x80808080u;
            float s = 0, t = 0, q = 1.0f;
            uint32_t uv = 0, fog = 0xff;
            GsVertex queue[3];
            int queued = 0;
            uint64_t batchKey[11] = {};
            bool batchOpen = false, skip = false;
            // A register of the batch's key was written (or the path, the place) since openBatch last compared them: a 3D
            // frame has some 21,000 triangles and a few hundred changes.
            bool changed = true;
            // How the open batch's vertices are made from the GS's (openBatch, toVertex).
            struct Map
            {
                float offsetX = 0, offsetY = 0, scaleX = 1, scaleY = 1, originX = 0, originY = 0; // x = (X - offset) x scale + origin
                float u = 1, v = 1, frameU = 1, frameV = 1; // a texel's share of the texture; a read of the frame's images
                bool texels = false;                        // FST: UV in texels
            } map;
            // The queue's vertices as made for the batch `serial` (a strip's serve three triangles). plain: the batch's
            // triangles go in as they are (not read at the GS's pixel corner, triangle()).
            Vertex made[3];
            uint64_t madeFor[3] = {}, serial = 0;
            bool plain = false;
            Material material;
            // The open batch's texels are held to one sprite's (holdToSprite); inSprite while its triangles go in.
            bool spriteHeld = false, inSprite = false;
            // The GIF path of the qword being read (1 VU1's XGKICK, 2 VIF1 DIRECT, 3 the GIF channel); the open batch's,
            // and whether a sprite went into it (widescreen: the game's 2D, narrowed).
            int path = 0, batchPath = 0;
            bool batchSprite = false;
            Placed place, batchPlace; // the place of the packet being read (widescreen), the open batch's
            // TEST's AFAIL FB_ONLY / RGB_ONLY: the pixels the alpha test fails still write their colour (only Z is kept).
            // A batch that writes Z draws its colour without the test, then its depth alone with the test.
            bool depthPass = false;
            // The batch draws into the shadows' buffer (its pixels, targetW x targetH, put over the screen's space).
            bool toTarget = false;
            float targetW = 512, targetH = 256;
            // The size the shadows' buffer was last drawn at (its renderer image's): a read of it with TEX0's own size
            // (512 x 256) is put in those texels (drawn at 512 x 224 by context 2's SCISSOR, read at 512 x 256).
            float shadowW = 512, shadowH = 256;
            uint32_t frameZbp = 0xa8; // ZBUF's ZBP as the draws into the shown frames last set it
            std::shared_ptr<const bozo::render::Texture> texture;
            std::vector<Vertex> batch;
            float clip[4] = {};
            // Per frame, for the trace.
            uint64_t triangles = 0, batches = 0, missingTextures = 0, uploads = 0, sends = 0;
        } g_gs;

        struct PendingDraw
        {
            float clip[4];
            Material material;
            std::vector<Vertex> vertices;
            std::shared_ptr<const bozo::render::Texture> texture;
            uint64_t frame = 0; // the FRAME register it was drawn with (its buffer: FBP, FBW, PSM, FBMSK)
            int path = 0;       // Gs::batchPath
            bool sprite = false; // Gs::batchSprite
            Placed place;        // Gs::place
        };
        std::vector<PendingDraw> g_pending;

        // The context the primitive draws with (PRIM.CTXT, or PRMODE's when PRMODECONT says so).
        int context() { return static_cast<int>(((g_gs.prmodecont & 1) ? g_gs.prim : g_gs.prmode) >> 9 & 1); }
        // The primitive's attributes (IIP, TME, FGE, ABE, AA1, FST, CTXT, FIX): PRIM's or PRMODE's.
        uint64_t attributes() { return (g_gs.prmodecont & 1) ? g_gs.prim : g_gs.prmode; }

    } // namespace

    void sync()
    {
        if (!g_worker || t_onWorker)
            return;
        for (Worker *w : {g_programs, g_worker}) // (the first one idle: all it had is with the second)
            if (w)
            {
                std::unique_lock<std::mutex> lock(w->m);
                w->done.wait(lock, [w] { return w->jobs.empty() && !w->busy; });
            }
    }

    void post(std::function<void()> job) { postJob(std::move(job)); }

    float (*widescreenWanted)() = nullptr;
    bool (*widescreenHudCentred)() = nullptr;
    void (*widescreenShown)(float) = nullptr;

    float widescreenAspect()
    {
        // BOFDQ_WIDESCREEN: 1 (16:9) or a shape, W:H (21:9, 43:18).
        static const float forced = []
        {
            const char *e = std::getenv("BOFDQ_WIDESCREEN");
            float w = 0.0f, h = 0.0f;
            if (e && std::sscanf(e, "%f:%f", &w, &h) == 2 && h > 0.0f && w / h > 4.0f / 3.0f)
                return w / h;
            return e && std::strcmp(e, "1") == 0 ? 16.0f / 9.0f : 0.0f;
        }();
        return forced > 0.0f ? forced : widescreenWanted ? widescreenWanted() : 0.0f;
    }

    namespace
    {
        std::atomic<float> g_camera{0.0f}; // the shape the view Scr_view_cam_matrix last built was widened to (the game thread's)
        float g_shown = 0.0f;              // the last published frame's shape, told to the window

        bool hudCentred()
        {
            static const bool forced = [] { const char *e = std::getenv("BOFDQ_WIDESCREEN_HUD"); return e && std::strcmp(e, "16:9") == 0; }();
            return forced || (widescreenHudCentred && widescreenHudCentred());
        }

        // A wide frame's 2D: what the GS paths other than VU1's drew (the HUD, menus, text, boxes), short of the whole
        // width (a clear, a fade, a backdrop, the letterbox bars: stretched with the picture) and not reading the frame.
        // The draws are put together into the pieces they make (their extents touching: a panel, its text), and each
        // piece is narrowed (3/4 in a 16:9 picture, 9/16 in 21:9's 64:27), which keeps its 4:3 shape, about the edge it is
        // near: a piece left of the middle keeps its distance from the left edge, one to the right from the right edge, one
        // in the middle stays there. In a picture wider than 16:9 the edges can be those of a 16:9 area in the middle
        // (hudCentred). In a frame without 3D a picture over the whole width (the title's backdrop) keeps its shape about
        // the middle; a flat fill stretches.
        // What a piece's shape does not tell comes with its packets (Place, bofdq_gs.h): the markers over the 3D are
        // narrowed about the point they mark (which the wide view has already put in its place), the speech balloons
        // about the middle with what lies on them, the party's bars and the D-Counter each as one piece.
        // BOFDQ_HUD_TRACE=1: the pieces of each frame.
        void adaptHud(std::vector<PendingDraw> &draws, const bozo::render::Screen &s, bool scene, float aspect)
        {
            const float left = s.originX, right = s.originX + s.width, w = s.width;
            const float narrow = (4.0f / 3.0f) / aspect;
            const float inset = hudCentred() && aspect > 16.0f / 9.0f ? w * 0.5f * (1.0f - (16.0f / 9.0f) / aspect) : 0.0f;
            static const bool traced = std::getenv("BOFDQ_HUD_TRACE") != nullptr;
            struct Box { size_t draw; float x0, y0, x1, y1; Place place; };
            std::vector<Box> boxes;
            for (size_t i = 0; i < draws.size(); ++i)
            {
                const PendingDraw &d = draws[i];
                const Material &m = d.material;
                if ((d.path == 1 && d.place.place != Place::Map) || d.vertices.empty() || m.fromFrame || m.target || m.source || m.sampleTarget)
                    continue;
                Box b{i, 1e9f, 1e9f, -1e9f, -1e9f, d.place.place};
                for (const Vertex &v : d.vertices)
                    b.x0 = std::min(b.x0, v.x), b.x1 = std::max(b.x1, v.x), b.y0 = std::min(b.y0, v.y), b.y1 = std::max(b.y1, v.y);
                if (b.place == Place::Marker)
                {
                    const float at = left + d.place.x;
                    for (Vertex &v : draws[i].vertices)
                        v.x = at + (v.x - at) * narrow;
                    if (traced)
                        std::printf("[bofdq:hud] marker %d: %.0f..%.0f, %.0f..%.0f\n", d.place.x, b.x0 - left, b.x1 - left, b.y0 - s.originY, b.y1 - s.originY);
                    continue;
                }
                if (b.place == Place::Map) // (its areas' outlines come from VU1)
                {
                    if (std::fabs(b.x0 - left) <= 1.0f && std::fabs(b.x1 - right) <= 1.0f)
                        continue; // (the cursor's line across the screen)
                    const float cx = left + w * 0.5f;
                    PendingDraw &map = draws[i];
                    for (Vertex &v : map.vertices)
                        v.x = cx + (v.x - cx) * narrow;
                    if (map.clip[0] > left || map.clip[2] < right)
                    {
                        map.clip[0] = cx + (map.clip[0] - cx) * narrow;
                        map.clip[2] = cx + (map.clip[2] - cx) * narrow;
                    }
                    continue;
                }
                if (b.x0 <= left + 0.5f && b.x1 >= right - 0.5f)
                {
                    if (!scene && m.textured)
                    {
                        const float cx = left + w * 0.5f;
                        for (Vertex &v : draws[i].vertices)
                            v.x = cx + (v.x - cx) * narrow;
                    }
                    continue;
                }
                boxes.push_back(b);
            }
            if (boxes.empty())
                return;
            std::sort(boxes.begin(), boxes.end(), [](const Box &a, const Box &b) { return a.x0 < b.x0; });
            // The balloons' own extents, joined where they touch, then what lies on one is part of it (its text).
            std::vector<Box> balloons;
            for (const Box &b : boxes)
                if (b.place == Place::Centre)
                    balloons.push_back(b);
            for (bool joined = true; joined;)
            {
                joined = false;
                for (size_t i = 0; i < balloons.size(); ++i)
                    for (size_t j = i + 1; j < balloons.size();)
                    {
                        Box &a = balloons[i];
                        const Box &b = balloons[j];
                        if (a.x0 <= b.x1 && b.x0 <= a.x1 && a.y0 <= b.y1 && b.y0 <= a.y1)
                        {
                            a = {a.draw, std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1), a.place};
                            balloons.erase(balloons.begin() + static_cast<std::ptrdiff_t>(j));
                            joined = true;
                        }
                        else
                            ++j;
                    }
            }
            for (Box &b : boxes)
                if (b.place == Place::None)
                    for (const Box &o : balloons)
                        if (b.x0 >= o.x0 - 1.0f && b.x1 <= o.x1 + 1.0f && b.y0 >= o.y0 - 1.0f && b.y1 <= o.y1 + 1.0f)
                        {
                            b.place = Place::Centre;
                            break;
                        }
            std::vector<size_t> parent(boxes.size());
            for (size_t i = 0; i < parent.size(); ++i)
                parent[i] = i;
            const auto find = [&](size_t i) { while (parent[i] != i) i = parent[i] = parent[parent[i]]; return i; };
            constexpr float kGapX = 10.0f, kGapY = 2.0f; // (a word space of the menus' font is about 9 pixels)
            for (size_t i = 0; i < boxes.size(); ++i)
                for (size_t j = i + 1; j < boxes.size(); ++j)
                {
                    if (boxes[i].place != boxes[j].place)
                        continue;
                    if (boxes[i].place != Place::None ||
                        (boxes[j].x0 <= boxes[i].x1 + kGapX && boxes[j].y0 <= boxes[i].y1 + kGapY && boxes[i].y0 <= boxes[j].y1 + kGapY))
                        parent[find(j)] = find(i);
                }
            std::vector<float> g0(boxes.size(), 1e9f), g1(boxes.size(), -1e9f), top(boxes.size(), 1e9f);
            for (size_t i = 0; i < boxes.size(); ++i)
            {
                const size_t r = find(i);
                g0[r] = std::min(g0[r], boxes[i].x0);
                g1[r] = std::max(g1[r], boxes[i].x1);
                top[r] = std::min(top[r], boxes[i].y0);
            }
            // What the "Information" label (Place::Left) is about: the text after it, at x 96 whatever its length (the
            // game's text comes later, by itself), its second line under the first.
            const auto information = [&](size_t r)
            {
                for (size_t i = 0; i < boxes.size(); ++i)
                    if (find(i) == i && boxes[i].place == Place::Left && g0[r] >= g1[i] && g0[r] < g1[i] + 24.0f &&
                        top[r] >= top[i] - 2.0f && top[r] < top[i] + 30.0f)
                        return true;
                return false;
            };
            for (size_t i = 0; i < boxes.size(); ++i)
            {
                const size_t r = find(i);
                const Place place = boxes[i].place;
                const float at = place == Place::Left || place == Place::Party || (place == Place::None && information(r)) ? 0.0f
                                 : place == Place::Centre ? 0.5f
                                                          : ((g0[r] + g1[r]) * 0.5f - left) / w;
                const float anchor = at < 0.4f ? left : at > 0.6f ? right : left + w * 0.5f;
                const float to = at < 0.4f ? left + inset : at > 0.6f ? right - inset : anchor;
                const auto in = [=](float x) { return to + (x - anchor) * narrow; };
                PendingDraw &d = draws[boxes[i].draw];
                if (traced)
                    std::printf("[bofdq:hud] piece %zu (%.0f..%.0f) place %d at %.2f: %.0f..%.0f, %.0f..%.0f %s %08x\n", r, g0[r] - left, g1[r] - left,
                                static_cast<int>(place), at, boxes[i].x0 - left, boxes[i].x1 - left, boxes[i].y0 - s.originY, boxes[i].y1 - s.originY,
                                d.material.textured ? "textured" : "flat", d.vertices[0].rgba);
                for (Vertex &v : d.vertices)
                    v.x = in(v.x);
                d.clip[0] = in(d.clip[0]);
                d.clip[2] = in(d.clip[2]);
            }
        }
    } // namespace

    void beginPlace(const uint8_t *ram, Place place, int x)
    {
        g_openPlace[0] = g_openPlace[1] = {};
        if (widescreenAspect() <= 0.0f)
            return;
        for (int k = 0; k < (place == Place::Map ? 2 : 1); ++k) // (the map writes to both buffers)
        {
            std::memcpy(&g_openPlace[k].start, ram + kPacketPointers[k], 4);
            g_openPlace[k].start &= 0x1ffffffu;
            g_openPlace[k].placed = {place, static_cast<int16_t>(x)};
        }
    }
    void endPlace(const uint8_t *ram)
    {
        for (int k = 0; k < 2; ++k)
        {
            PlaceMark &m = g_openPlace[k];
            if (!m.start)
                continue;
            std::memcpy(&m.end, ram + kPacketPointers[k], 4);
            m.end &= 0x1ffffffu;
            if (m.end > m.start)
                g_places.push_back(m);
            m = {};
        }
    }
    void clearPlaces(uint32_t buffer)
    {
        buffer &= 0x1ffffffu;
        const uint32_t scene = kSceneBuffers + (buffer - kPacketBuffers) / kPacketBuffer * kSceneBuffer;
        std::erase_if(g_places, [=](const PlaceMark &m)
                      { return (m.start >= buffer && m.start < buffer + kPacketBuffer) || (m.start >= scene && m.start < scene + kSceneBuffer); });
    }

    void noteCamera(float aspect) { g_camera.store(aspect, std::memory_order_relaxed); }
    float viewWidth()
    {
        const float aspect = g_camera.load(std::memory_order_relaxed);
        return aspect > 0.0f ? aspect / (4.0f / 3.0f) : 1.0f;
    }

    namespace
    {
    bozo::render::Screen frameScreen()
    {
        // The game draws a 512 x 224 frame (set_dbuff_sub: field-height buffers, Shift_triple_buff; the scissor ends at
        // x 511), which the display stretches to the whole screen with its lines doubled: the screen is that frame, the
        // window draws it at its size.
        // Its origin is the draw environment's XYOFFSET_1 (sceGsPutDrawEnv's, native: Gs::xyoffset's start), not the
        // register as the game's packets last set it: Navi_trans moves XYOFFSET_1 for the minimap's tiles (their place in
        // its box, following Ryu), which toVertex then subtracts from the vertices like the GS.
        bozo::render::Screen s;
        s.originX = static_cast<float>(kFrameXyoffset & 0xffff) / 16.0f;
        s.originY = static_cast<float>((kFrameXyoffset >> 32) & 0xffff) / 16.0f;
        s.width = 512.0f;
        s.height = 224.0f;
        // The Z buffer is 16-bit (ZBUF's PSM 0xa, PSMZ16S, as the game's packets set ZBUF_1: 0x3a0000a8) and its Z
        // stays within 0..65535 (twelve saves: the towns, the dungeons, the ending). Over the renderer's 24-bit default the
        // whole scene took 1/256 of the depth's range, a GS Z a step of the GPU's depth and of its float's precision
        // (window depth near 1): where a model's parts come within a Z or two (an arm against the chest, a collar),
        // which one was in front changed from frame to frame as the characters' idle moved them a fraction of a pixel,
        // and their pixels flickered (issue 8).
        s.depthMax = 65535.0f;
        return s;
    }
    } // namespace

    bozo::render::Screen screen()
    {
        sync();
        return frameScreen();
    }

    namespace
    {
        uint64_t g_frames = 0; // the frames presented (BOFDQ_DRAW_AT counts them)
        constexpr int kCopyPath = 4; // PendingDraw::path of a frame copy (frameCopy)

        // The frame so far copied whole into one of the renderer's images (its own size: the frame's), at this place of
        // the frame's draws: the memory card's picture (bofdq_scshot.cpp), taken before the frame's fade is drawn.
        // gsSize: the image at the GS's 512 x 224 (a copy the game reads back filtered, as the GS filters it: each
        // read softens by a GS pixel, not by one of the window's).
        PendingDraw frameCopy(uint8_t image, uint8_t source = 0, bool gsSize = false)
        {
            const bozo::render::Screen s = screen();
            Material m;
            m.textured = false;
            m.depthTest = false;
            m.depthWrite = false;
            m.blend = Material::Blend::Opaque;
            m.target = image;
            m.fromFrame = 1;
            m.source = source;
            m.nearest = true;
            if (gsSize)
            {
                m.targetWidth = 512;
                m.targetHeight = 224;
            }
            const float xy[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
            std::vector<Vertex> v(6);
            for (size_t i = 0; i < 6; ++i)
            {
                v[i].x = s.originX + xy[i][0] * s.width;
                v[i].y = s.originY + xy[i][1] * s.height;
                v[i].u = xy[i][0];
                v[i].v = xy[i][1];
                v[i].rgba = 0x80808080u;
            }
            // Asked for by the game's drawing (the shadows, the previous frame, the save's picture), not one of the
            // port's own draws (path 0: a movie's, which keep a frame 4:3): the field's and the battles' every frame.
            return {{s.originX, s.originY, s.originX + s.width, s.originY + s.height}, m, std::move(v), nullptr, 0,
                    kCopyPath};
        }

        // The batches' vertex buffers, kept from one frame to the next (each grew from nothing again otherwise).
        std::vector<std::vector<Vertex>> g_spareVertices;
        std::vector<Vertex> takeVertices()
        {
            if (g_spareVertices.empty())
                return {};
            std::vector<Vertex> v = std::move(g_spareVertices.back());
            g_spareVertices.pop_back();
            v.clear();
            return v;
        }

        void flush()
        {
            Gs &gs = g_gs;
            if (gs.batchOpen && !gs.batch.empty() && !gs.skip)
            {
                PendingDraw d{{gs.clip[0], gs.clip[1], gs.clip[2], gs.clip[3]}, gs.material, std::move(gs.batch), gs.texture,
                              gs.batchKey[8], gs.batchPath, gs.batchSprite, gs.batchPlace};
                if (gs.depthPass)
                {
                    PendingDraw z = d;
                    d.material.alphaTest = false;
                    d.material.depthWrite = false;
                    z.material.colourMask = 0;
                    g_pending.push_back(std::move(d));
                    g_pending.push_back(std::move(z));
                }
                else
                    g_pending.push_back(std::move(d));
                ++gs.batches;
                gs.batch = takeVertices();
            }
            gs.batch.clear();
            gs.batchOpen = false;
        }

        // REGION_REPEAT (CLAMP's WMS / WMT 3): the texel u read as (u & MINU) | MAXU, v as (v & MINV) | MAXV (the name
        // entry screen's frames: a panel's left edge, then its middle columns 160..175 repeated across, then its right
        // edge). The renderer samples a texture as it is, so the texture remapped that way is made here, by texture and
        // CLAMP, and drawn with plain repeat.
        std::shared_ptr<const bozo::render::Texture> regionRepeat(const std::shared_ptr<const bozo::render::Texture> &t,
                                                                  uint64_t clamp)
        {
            struct Made
            {
                uint64_t version = 0;
                std::shared_ptr<const bozo::render::Texture> texture;
            };
            static std::unordered_map<uint64_t, Made> made;
            static uint64_t versions = 0;
            if (made.size() > 1024)
                made.clear();
            const uint64_t key = t->key ^ (clamp * 0xc2b2ae3d27d4eb4full);
            Made &m = made[key];
            if (m.texture && m.version == t->version)
                return m.texture;
            const uint32_t wms = clamp & 3u, wmt = (clamp >> 2) & 3u;
            const uint32_t mu = (clamp >> 4) & 0x3ffu, fu = (clamp >> 14) & 0x3ffu;
            const uint32_t mv = (clamp >> 24) & 0x3ffu, fv = (clamp >> 34) & 0x3ffu;
            const uint32_t w = t->width, h = t->height;
            auto out = std::make_shared<bozo::render::Texture>();
            out->width = w;
            out->height = h;
            out->rgba.resize(static_cast<size_t>(w) * h);
            out->key = key;
            out->asset = t->asset;
            out->version = ++versions;
            for (uint32_t y = 0; y < h; ++y)
            {
                const uint32_t sy = wmt == 3 ? ((y & mv) | fv) % h : y;
                for (uint32_t x = 0; x < w; ++x)
                {
                    const uint32_t sx = wms == 3 ? ((x & mu) | fu) % w : x;
                    out->rgba[static_cast<size_t>(y) * w + x] = t->rgba[static_cast<size_t>(sy) * w + sx];
                }
            }
            m.version = t->version;
            m.texture = out;
            return out;
        }

        // A host-to-local transfer's texels (gs.image, its rectangle's rows: all of them, or as many as came) kept as an
        // upload; an upload into the shadows' page makes it a texture again (gs.shadowDrawn).
        void keepImage(uint64_t trxreg)
        {
            Gs &gs = g_gs;
            // The draws before it used the texels it replaces (the game streams several images through one texture slot
            // in a frame: the title's logo pieces, the text): the batch so far is closed, the next draw decodes the new
            // texels.
            flush();
            bofdq::tex::upload(gs.bitbltbuf, gs.trxpos, trxreg, gs.image.data(), gs.image.size());
            ++gs.uploads;
            if (((gs.bitbltbuf >> 32) & 0x3fffu) == kShadowPage * 32u)
                gs.shadowDrawn = false;
        }

        // An IMAGE packet that ended short of its rectangle (imageShort), before anything reads the GS memory (a draw, the
        // next transfer, the frame's end): its whole rows written, as the GS writes texels as they come. The transfer stays
        // open (its next IMAGE packet completes it).
        void imageCut()
        {
            Gs &gs = g_gs;
            if (!gs.imageShort)
                return;
            gs.imageShort = false;
            const uint32_t psm = (gs.bitbltbuf >> 56) & 0x3f;
            const uint32_t bpp = psm == 0 ? 32 : psm == 1 ? 24 : (psm == 2 || psm == 0xa) ? 16 : psm == 0x13 ? 8 : psm == 0x14 ? 4 : 32;
            const uint64_t rowBytes = ((gs.trxreg & 0xfff) * bpp + 7) / 8;
            const uint64_t rows = rowBytes ? gs.image.size() / rowBytes : 0;
            if (!gs.imaging || !rows)
                return;
            keepImage((gs.trxreg & ~(0xfffull << 32)) | rows << 32);
            if (trace())
                std::printf("[bofdq:gs] IMAGE transfer ended short: %llu of %llu rows kept\n", (unsigned long long)rows,
                            (unsigned long long)((gs.trxreg >> 32) & 0xfff));
        }

        // The material from the GS registers of the primitive's context.
        void openBatch()
        {
            Gs &gs = g_gs;
            imageCut(); // (the texels it may read)
            if (gs.batchOpen && !gs.changed)
                return;
            gs.changed = false;
            const int c = context();
            const uint64_t attr = attributes();
            const uint64_t key[11] = {(attr & 0x7f8) | static_cast<uint64_t>(gs.path) << 32 | static_cast<uint64_t>(gs.colclamp) << 40 | static_cast<uint64_t>(gs.place.place) << 48 | static_cast<uint64_t>(gs.place.x & 0xfff) << 52, gs.tex0[c], gs.tex1[c], gs.clamp[c], gs.alpha[c], gs.test[c], gs.zbuf[c],
                                      gs.fogcol, gs.frame[c], gs.scissor[c], gs.xyoffset[c]};
            if (gs.batchOpen && std::equal(key, key + 11, gs.batchKey))
                return;
            flush();
            std::copy(key, key + 11, gs.batchKey);
            gs.batchOpen = true;
            gs.skip = false;
            gs.batchPath = gs.path;
            gs.batchPlace = gs.place;
            gs.batchSprite = false;
            Material m;
            const bool tme = (attr >> 4) & 1, fge = (attr >> 5) & 1, abe = (attr >> 6) & 1;
            m.textured = tme;
            gs.texture = nullptr;
            if (tme)
            {
                const uint64_t tex0 = gs.tex0[c];
                m.tex0 = tex0;
                const uint32_t tfx = static_cast<uint32_t>(tex0 >> 35 & 3u);
                m.textureFunction = tfx == 1 ? Material::TextureFunction::Decal
                                    : tfx == 2 ? Material::TextureFunction::Highlight
                                    : tfx == 3 ? Material::TextureFunction::Highlight2
                                               : Material::TextureFunction::Modulate;
                m.textureAlpha = (tex0 >> 34 & 1u) != 0;
                const bool shadows = (tex0 & 0x3fffu) == kShadowPage * 32u && gs.shadowDrawn;
                // Another of the three frame buffers read whole: the picture shown last. The battles' entry (the field
                // zoomed in, blurred and faded to black while the battle loads): the field is no longer drawn, each
                // frame starts from the last one, copied with a sprite whose texture is the buffer drawn the frame before
                // (TEX0 at its block, 512 x 256 CT24; its UVs a little inside the picture: the zoom), then blurred and
                // dimmed (the shadows' buffer's block below, a byte step). Not uploaded, it was skipped: the screen went
                // black but for the effect's lights.
                const uint32_t tbp = static_cast<uint32_t>(tex0 & 0x3fffu);
                const uint32_t fbp = static_cast<uint32_t>(gs.frame[c] & 0x1ffu) * 32u;
                const bool shown = (tbp == 0x0000u || tbp == 0x0700u || tbp == 0x0e00u) && tbp != fbp &&
                                   (fbp == 0x0000u || fbp == 0x0700u || fbp == 0x0e00u);
                gs.texture = shadows || shown ? nullptr : bofdq::tex::fromTex0(tex0);
                if (shown)
                {
                    g_pending.push_back(frameCopy(kShownImage, Material::kPreviousFrame, true));
                    m.fromFrame = 1;
                    m.source = kShownImage;
                }
                if (!gs.texture && !shadows && !shown) // (the shadows' buffer, the last picture: the renderer's images)
                {
                    ++gs.missingTextures;
                    gs.skip = true; // not uploaded (a frame buffer read back, or texels sent another way): not drawn yet
                }
                m.nearest = ((gs.tex1[c] >> 5) & 1u) == 0;
                // Material::alphaWeightedFilter (BozoEngine PR #258, 0.7.32), for the GIF's path 2: the game's 2D
                // pictures (the title, the menus, the fonts), drawn at the GS's 512 x 224 texel for pixel (the title's
                // logo and copyright from textures twice as tall: every other row read whole), so the GS gives each
                // texel's own colour x alpha. Drawn larger, the port samples between texels, and their fading edges (an
                // anti-aliased palette: colour and alpha falling together) multiplied after filtering lost light: the
                // copyright 15 % darker than on PCSX2 (24.4 against 28.9; 28.85 weighted). Not the 3D (path 1): the GS
                // filters those between texels itself (weighted, a lit locker's top went 15 levels over PCSX2's).
                m.alphaWeightedFilter = gs.path == 2;
                const uint32_t wms = gs.clamp[c] & 3u, wmt = (gs.clamp[c] >> 2) & 3u;
                m.clampU = wms == 1 || wms == 2;
                m.clampV = wmt == 1 || wmt == 2;
                // REGION_CLAMP (2): the texel coordinates held to [MIN, MAX] (the game fills a band with one corner of a
                // texture this way: its logo screens' sprites, u 0..512 held to texels 0..3).
                if (wms == 2 || wmt == 2)
                {
                    const float tw = static_cast<float>(1u << ((tex0 >> 26) & 15u));
                    const float th = static_cast<float>(1u << ((tex0 >> 30) & 15u));
                    const uint64_t cl = gs.clamp[c];
                    auto bounds = [](uint32_t mode, uint32_t lo, uint32_t hi, float size, float &a, float &b)
                    {
                        if (mode == 2)
                            a = (static_cast<float>(lo) + 0.5f) / size, b = (static_cast<float>(hi) + 0.5f) / size;
                        else if (mode == 1)
                            a = 0.0f, b = 1.0f;
                        else
                            a = -1e6f, b = 1e6f; // repeat: no bound
                    };
                    bounds(wms, static_cast<uint32_t>(cl >> 4 & 0x3ff), static_cast<uint32_t>(cl >> 14 & 0x3ff), tw, m.uvBounds[0], m.uvBounds[2]);
                    bounds(wmt, static_cast<uint32_t>(cl >> 24 & 0x3ff), static_cast<uint32_t>(cl >> 34 & 0x3ff), th, m.uvBounds[1], m.uvBounds[3]);
                    if (shown) // (in the last picture's UVs: toVertex)
                    {
                        m.uvBounds[0] *= tw / 512.0f, m.uvBounds[2] *= tw / 512.0f;
                        m.uvBounds[1] *= th / 224.0f, m.uvBounds[3] *= th / 224.0f;
                    }
                }
                if ((wms == 3 || wmt == 3) && gs.texture)
                {
                    m.region = gs.clamp[c]; // (the renderer's texture key)
                    gs.texture = regionRepeat(gs.texture, gs.clamp[c]);
                }
                m.useQ = ((attr >> 8) & 1) == 0;
            }
            if (abe)
            {
                const uint64_t a = gs.alpha[c];
                m.gsBlend = true;
                m.blendA = a & 3;
                m.blendB = (a >> 2) & 3;
                m.blendC = (a >> 4) & 3;
                m.blendD = (a >> 6) & 3;
                m.blendFix = static_cast<uint8_t>(a >> 32);
                // COLCLAMP 0: the GS keeps the blend's low 8 bits. The shadows' and the battles' move range's passes
                // into the shadows' buffer (context 2) add 0x80 (Cs x FIX 0x80 + Cd) onto the cleared buffer that way, a
                // closed volume tested against the scene's depth: 0x80 + 0x80 wraps to 0, so a pixel stays lit only where
                // the volume's surfaces passed an odd number of times, where it meets the floor (a stencil shadow's
                // parity). Clamped, every surface lit (the ring a whole bright cylinder, twice PCSX2's green). With the
                // buffer only ever 0 or 0x80 there, Cs - Cd (A Cs, B Cd, C FIX 0x80, D 0) is the same sum.
                if (gs.colclamp == 0 && m.blendA == 0 && m.blendB == 2 && m.blendC == 2 && m.blendD == 1 && m.blendFix == 0x80)
                {
                    m.blendB = 1;
                    m.blendD = 2;
                }
                // (Cs - Cd) x FIX 1 + Cd, flat: the battles' entry's fade, a pass a frame with its red sprite (0x80 0 0)
                // between the zoomed copy of the last picture and the blur. On the GS, floor((Cs - Cd) / 128) + Cd: G
                // and B lose a level a frame (floor(-Cd / 128) = -1), R below 0x80 keeps its own (0 / 128) and the field
                // fades to red over the entry's 40 frames (PCSX2's software renderer: G and B 0 by the 20th, R 20 to 8
                // through the copies' and the blur's truncation: setGsArithmetic). The GPU's rounding to nearest adds a
                // level of red instead and keeps the rest.
                // Drawn as the GS's step: Cd - Cs, Cs one level of G and B (toVertex). PCSX2's hardware renderer shows
                // a neutral grey fade: not the GS's.
                gs.fadeStep = !tme && m.blendA == 0 && m.blendB == 1 && m.blendC == 2 && m.blendD == 1 && m.blendFix == 1;
                if (gs.fadeStep)
                {
                    m.blendA = 2;
                    m.blendB = 0;
                    m.blendFix = 0x80;
                }
            }
            else
            {
                m.blend = Material::Blend::Opaque;
                gs.fadeStep = false;
            }
            const uint64_t test = gs.test[c];
            if (test & 1u)
            {
                m.alphaTest = true;
                m.alphaFunc = static_cast<Material::AlphaFunc>((test >> 1) & 7u);
                m.alphaRef = static_cast<uint8_t>(test >> 4);
            }
            // DATE (TEST bit 14): drawn only where the destination alpha's bit 7 is DATM. The characters' outlines: an
            // inflated dark mesh drawn where the frame's alpha is 0x80 and up (the room), not over the character (its
            // pixels written with alpha 0). The frame's alpha starts each frame at 0x80 (publish): on the PS2 the room's
            // draws leave it as an earlier clear set it.
            if ((test >> 14) & 1u)
                m.destinationAlpha = ((test >> 15) & 1u) ? Material::DestinationAlpha::Set : Material::DestinationAlpha::Clear;
            // The frame buffers the game shows are its three 512 x 224 CT32 buffers (FBP 0x00, 0x38, 0x70:
            // set_dbuff_sub's triple buffer). A draw into another buffer renders to a texture (the characters' shapes
            // into a 16-bit image at FBP 0xc8, sampled later for their shadows): not drawn into the frame yet.
            // The shadows' buffer (FBP 0xc8, block 0x1900: CT16S, 512 x 256 by its context's SCISSOR) is the renderer's
            // auxiliary image 1: the characters drawn into it, then read by the floor's projected pass (TEX0 at block
            // 0x1900, from VU1's packets). Another buffer is not known: its draws are left out.
            gs.toTarget = false;
            {
                const uint32_t fbp = static_cast<uint32_t>(gs.frame[c] & 0x1ffu);
                if (fbp == kShadowPage)
                {
                    const uint64_t sc = gs.scissor[c];
                    gs.toTarget = true;
                    gs.shadowDrawn = true;
                    gs.targetW = static_cast<float>(((sc >> 16) & 0x7ff) + 1);
                    gs.targetH = static_cast<float>(((sc >> 48) & 0x7ff) + 1);
                    gs.shadowW = gs.targetW;
                    gs.shadowH = gs.targetH;
                    m.target = kShadowImage;
                    m.targetWidth = static_cast<uint16_t>(gs.targetW);
                    m.targetHeight = static_cast<uint16_t>(gs.targetH);
                }
                else if (fbp != 0x00 && fbp != 0x38 && fbp != 0x70)
                {
                    // The memory card's picture (Mc_scshot_buff_copy's sprite, bofdq_scshot.cpp): natively the frame so
                    // far copied into the renderer's image, here in the stream (the batch before was flushed above).
                    if (bofdq::scshot::drawn(gs.frame[c]))
                        g_pending.push_back(frameCopy(bofdq::scshot::kImage));
                    gs.skip = true;
                }
                else
                    gs.frameZbp = static_cast<uint32_t>(gs.zbuf[c] & 0x1ffu);
            }
            if (tme && (gs.tex0[c] & 0x3fffu) == kShadowPage * 32u && gs.shadowDrawn)
            {
                m.fromFrame = 1;
                m.source = kShadowImage;
                gs.texture = nullptr;
            }
            const bool zte = (test >> 16) & 1u;
            const uint32_t ztst = (test >> 17) & 3u;
            m.depthTest = zte && ztst >= 2;
            m.depthGreater = ztst == 3;
            m.depthWrite = zte && ((gs.zbuf[c] >> 32) & 1u) == 0;
            // A draw into the shadows' buffer at the frame's size that tests the frame's own Z buffer (ZBUF's ZBP the
            // frame draws') is tested against the scene's depth (the renderer's frameDepth), as on the GS: the
            // characters' shadows and the battles' move range (context 2, GEQUAL: the floor in front hides the ring's
            // far side), the opening's light shafts (the room in front hides them). In the image's own empty depth they
            // passed everywhere (the ring whole and bright, the shafts white).
            m.frameDepth = gs.toTarget && m.depthTest && (gs.zbuf[c] & 0x1ffu) == gs.frameZbp && gs.targetW == 512.0f &&
                           gs.targetH == 224.0f;
            if (m.frameDepth)
                m.targetWidth = m.targetHeight = 0; // (the renderer's image then takes the frame's size, as its depth)
            // AFAIL (TEST bits 12-13): 1 FB_ONLY and 3 RGB_ONLY keep a failing pixel's colour, so the test decides only
            // its depth (the name entry screen's clear: alpha 0 against "alpha >= 0x80", every pixel written black).
            const uint32_t afail = static_cast<uint32_t>(test >> 12) & 3u;
            gs.depthPass = false;
            if (m.alphaTest && (afail == 1 || afail == 3))
            {
                if (m.depthWrite)
                    gs.depthPass = true;
                else
                    m.alphaTest = false;
            }
            // A filtered 2D draw that keeps only alpha EQUAL to its reference (the map's and minimap's IN, its markers:
            // texels of alpha 0x80 or 0) reads whole texels. Read between texels, as at the GS's pixel corner, every
            // texel next to a clear one mixes down to 0x40 and fails: the IN lost a column of each 2-texel stroke and
            // the edges of the rest, thin and broken (PCSX2 the same, with bilinear). On the console its strokes are
            // whole, as with PCSX2's Nearest (issue 7). Filtering cannot add a pixel to such a draw, only take them.
            if (gs.path == 2 && tme && m.alphaTest && m.alphaFunc == Material::AlphaFunc::Equal)
                m.nearest = true;
            const uint32_t fbmsk = static_cast<uint32_t>(gs.frame[c] >> 32);
            m.colourMask = 0;
            for (int k = 0; k < 4; ++k)
                if (((fbmsk >> (8 * k)) & 0xffu) != 0xffu)
                    m.colourMask |= 1u << k;
            if (m.colourMask == 0 && !m.depthWrite)
                gs.skip = true;
            m.directColour = !tme;
            m.frameAlpha = true; // the alpha the GS writes (As), which the outlines' destination alpha test reads
            if (fge)
            {
                m.fog = true;
                m.fogColour = static_cast<uint32_t>(gs.fogcol & 0xffffffu);
            }
            // SCISSOR in the frame's primitive coordinates (the vertices are put there whatever the context's XYOFFSET:
            // toVertex); a draw into the shadows' buffer is held to it whole.
            const uint64_t sc = gs.scissor[c];
            const bozo::render::Screen s = frameScreen();
            if (gs.toTarget)
            {
                gs.clip[0] = s.originX;
                gs.clip[1] = s.originY;
                gs.clip[2] = s.originX + s.width;
                gs.clip[3] = s.originY + s.height;
            }
            else
            {
                gs.clip[0] = s.originX + static_cast<float>(sc & 0x7ff);
                gs.clip[2] = s.originX + static_cast<float>((sc >> 16) & 0x7ff) + 1.0f;
                gs.clip[1] = s.originY + static_cast<float>((sc >> 32) & 0x7ff);
                gs.clip[3] = s.originY + static_cast<float>((sc >> 48) & 0x7ff) + 1.0f;
            }
            gs.material = m;
            gs.spriteHeld = false;
            ++gs.serial;
            gs.plain = !tme || (gs.path != 2 && m.source != kShownImage);
            Gs::Map &map = gs.map;
            map = {};
            // Each context's own XYOFFSET, put in the frame's (XYOFFSET_1's) primitive coordinates. (The GS's pixel
            // corner is in the texture's coordinates: cornerTexels.)
            map.offsetX = static_cast<float>(gs.xyoffset[c] & 0xffff) / 16.0f;
            map.offsetY = static_cast<float>((gs.xyoffset[c] >> 32) & 0xffff) / 16.0f;
            map.originX = s.originX;
            map.originY = s.originY;
            if (gs.toTarget) // the buffer's pixels over the screen's space (the renderer maps it onto the image)
            {
                map.scaleX = s.width / gs.targetW;
                map.scaleY = s.height / gs.targetH;
            }
            const float tw = static_cast<float>(1u << ((gs.tex0[c] >> 26) & 15u));
            const float th = static_cast<float>(1u << ((gs.tex0[c] >> 30) & 15u));
            map.texels = ((attr >> 8) & 1) != 0;
            map.u = 1.0f / tw;
            map.v = 1.0f / th;
            if (m.fromFrame && m.source == kShadowImage)
            {
                // The shadows' buffer read with TEX0's size: its texels over the image as it was drawn.
                map.frameU = tw / gs.shadowW;
                map.frameV = th / gs.shadowH;
            }
            else if (m.fromFrame && m.source == kShownImage)
            {
                // The last picture (512 x 224) read with TEX0's size.
                map.frameU = tw / 512.0f;
                map.frameV = th / 224.0f;
            }
        }

        Vertex toVertex(const GsVertex &g)
        {
            const Gs::Map &map = g_gs.map;
            Vertex v;
            v.x = (g.x - map.offsetX) * map.scaleX + map.originX;
            v.y = (g.y - map.offsetY) * map.scaleY + map.originY;
            v.z = g.z;
            v.rgba = g_gs.fadeStep ? (g.rgba & 0xff000000u) | 0x010100u : g.rgba; // (the fade's step: G and B a level)
            v.fog = g.fog;
            if (map.texels) // FST: UV in texels
            {
                v.u = g.u * map.u * map.frameU;
                v.v = g.v * map.v * map.frameV;
                v.q = 1.0f;
            }
            else
            {
                const float q = g.q != 0.0f ? g.q : 1.0f;
                v.u = g.s / q * map.frameU;
                v.v = g.t / q * map.frameV;
                v.q = q;
            }
            return v;
        }

        // The GS takes a pixel at its corner: pixel x is covered for x0 <= x < x1 and its texel read at UV(x); the
        // renderer reads at the pixel's centre (x + 0.5). The game's sprites start their UVs half a texel in (the
        // portraits at u 40.5 for texels 40..47): read at the centre they took the next texel, and magnified the last row
        // and column read past the picture into its neighbour in the texture (thin lines along the HUD's portraits, boxes
        // and map frame). So the texture's coordinates (UV, or S, T and Q, which the GS interpolates on the screen) go
        // back half a pixel each way along their screen gradients, and the renderer's centre reads what the GS read at
        // the corner. (The primitives used to move half a pixel instead: magnified, the picture's top rows and left
        // columns were then left to whatever reached past the screen's edge, the 3D scene above a cutscene's black band.)
        void cornerTexels(GsVertex &a, GsVertex &b, GsVertex &c)
        {
            const float x1 = b.x - a.x, y1 = b.y - a.y, x2 = c.x - a.x, y2 = c.y - a.y;
            const float det = x1 * y2 - x2 * y1;
            if (std::fabs(det) < 1e-6f)
                return;
            auto shift = [&](float GsVertex::*f)
            {
                const float f1 = b.*f - a.*f, f2 = c.*f - a.*f;
                const float half = 0.5f * ((f1 * y2 - f2 * y1) + (x1 * f2 - x2 * f1)) / det;
                a.*f -= half;
                b.*f -= half;
                c.*f -= half;
            };
            if ((attributes() >> 8) & 1) // FST: UV in texels
            {
                shift(&GsVertex::u);
                shift(&GsVertex::v);
            }
            else
            {
                shift(&GsVertex::s);
                shift(&GsVertex::t);
                shift(&GsVertex::q);
            }
        }

        bool holdToSprite(const GsVertex &a, const GsVertex &b);

        // Half of a rectangle drawn as two triangles (the HUD's digits, a glyph a quad of path 2): its sides along the
        // axes, U by X alone and V by Y alone, one Q. tl and br: the rectangle's corners, both halves giving the same.
        bool rectangleHalf(const GsVertex &a, const GsVertex &b, const GsVertex &c, GsVertex &tl, GsVertex &br)
        {
            const GsVertex *p[3] = {&a, &b, &c};
            const float x0 = std::min({a.x, b.x, c.x}), x1 = std::max({a.x, b.x, c.x});
            const float y0 = std::min({a.y, b.y, c.y}), y1 = std::max({a.y, b.y, c.y});
            if (x0 == x1 || y0 == y1 || a.q != b.q || a.q != c.q)
                return false;
            const GsVertex *left = nullptr, *right = nullptr, *top = nullptr, *bottom = nullptr;
            for (const GsVertex *v : p)
            {
                if (v->x != x0 && v->x != x1) // (a third X: not a rectangle's)
                    return false;
                if (v->y != y0 && v->y != y1)
                    return false;
                const GsVertex *&side = v->x == x0 ? left : right;
                if (side && (side->u != v->u || side->s != v->s))
                    return false;
                side = v;
                const GsVertex *&edge = v->y == y0 ? top : bottom;
                if (edge && (edge->v != v->v || edge->t != v->t))
                    return false;
                edge = v;
            }
            if (!left || !right || !top || !bottom)
                return false;
            tl = *left;
            tl.x = x0, tl.y = y0, tl.v = top->v, tl.t = top->t;
            br = *right;
            br.x = x1, br.y = y1, br.v = bottom->v, br.t = bottom->t;
            return true;
        }

        void triangle(GsVertex a, GsVertex b, GsVertex c)
        {
            openBatch();
            Gs &gs = g_gs;
            // A glyph drawn as a quad of triangles is read as a sprite is: at the GS's pixel corner (cornerTexels: the two
            // halves share one gradient) and held to its texels (holdToSprite). The window's last column of a digit read
            // the font's next column, the next glyph's edge (a dotted line down the 7 of 171, from the 8), and its first
            // column half the glyph's first.
            GsVertex tl, br;
            if (!gs.inSprite && gs.path == 2 && gs.material.textured && rectangleHalf(a, b, c, tl, br) && holdToSprite(tl, br))
            {
                cornerTexels(a, b, c);
                for (const GsVertex *g : {&a, &b, &c})
                    g_gs.batch.push_back(toVertex(*g));
                ++g_gs.triangles;
                return;
            }
            // Sprites only: a model's triangles each have their own gradients, so the shift differed on the two sides of
            // a shared edge and the edge read texels from outside its patch of the texture (thin lines along the
            // characters' necks and hair, dark gaps close up). A model's texture half a pixel off is not seen.
            // The battles' entry's copy of the last picture is a full-screen strip (one gradient): read at the GS's corner
            // too, each copy the mean of two texels across, as the GS reads it (its blur, a frame at a time).
            if (pixelCorner() && gs.material.textured && (gs.inSprite || gs.material.source == kShownImage))
                cornerTexels(a, b, c);
            if (gs.spriteHeld && !gs.inSprite) // a triangle after a held sprite, in the same registers: not held
            {
                if (!gs.batch.empty())
                {
                    flush();
                    gs.batchOpen = true;
                }
                std::fill(gs.material.uvBounds, gs.material.uvBounds + 4, 0.0f);
                gs.spriteHeld = false;
            }
            for (const GsVertex *g : {&a, &b, &c})
                g_gs.batch.push_back(toVertex(*g));
            ++g_gs.triangles;
        }

        // The queue's three vertices as a triangle (flat: in the last one's colour).
        void queuedTriangle(bool flat)
        {
            Gs &gs = g_gs;
            openBatch();
            if (!gs.plain || gs.spriteHeld)
            {
                GsVertex a = gs.queue[0], b = gs.queue[1];
                if (flat)
                    a.rgba = b.rgba = gs.queue[2].rgba;
                triangle(a, b, gs.queue[2]);
                return;
            }
            ++gs.triangles;
            if (gs.skip)
                return;
            for (int k = 0; k < 3; ++k)
                if (gs.madeFor[k] != gs.serial)
                {
                    gs.made[k] = toVertex(gs.queue[k]);
                    gs.madeFor[k] = gs.serial;
                }
            const size_t at = gs.batch.size();
            gs.batch.insert(gs.batch.end(), gs.made, gs.made + 3);
            if (flat)
                gs.batch[at].rgba = gs.batch[at + 1].rgba = gs.made[2].rgba;
        }

        // A sprite's reads held to its own rectangle of texels. The GS draws the sprites into the 512 x 224 frame, reading
        // at each pixel x the texel under UV(x); the window magnifies that frame (x 1.9, y 3.2 at 960 x 720) and reads
        // between those points, and its last rows and columns took the texel past the sprite, its neighbour in the
        // texture: thin lines along the HUD's portraits, the Magic / Trap tags' stars, the map's frame. The rectangle, u0
        // at the sprite's left: floor(u0) to ceil(u1 - 0.5) - 1, the game's sprites giving 40..48 or 40.5..48.5 (half a
        // texel in, for the GS's pixel corner) for texels 40..47; mirrored (u0 > u1: the map frame's right half, the tags'
        // right ends, 207.5..167.5) floor(u1 + 0.5) to floor(u0). Held to those texels' centres, filtered or not (not to the texels
        // the GS reads at the frame's pixels alone: the text, two texel rows to a line, would lose its last row). Each
        // held sprite is a batch of its own.
        bool holdToSprite(const GsVertex &a, const GsVertex &b)
        {
            Gs &gs = g_gs;
            openBatch();
            Material &m = gs.material;
            const int c = context();
            const uint32_t wms = gs.clamp[c] & 3u, wmt = (gs.clamp[c] >> 2) & 3u;
            if (!pixelCorner() || !m.textured || m.fromFrame || m.sampleTarget || !gs.texture || wms == 2 || wmt == 2)
                return false; // (REGION_CLAMP: its own bounds)
            const Vertex va = toVertex(a), vb = toVertex(b);
            const float tw = static_cast<float>(1u << ((gs.tex0[c] >> 26) & 15u));
            const float th = static_cast<float>(1u << ((gs.tex0[c] >> 30) & 15u));
            // The rectangle along one axis: p0 at the sprite's left (top), p1 at its right (bottom), normalized, over
            // pixels; its texels' centres. Under REGION_REPEAT (a panel's strips: a tile of the texture repeated, the
            // strip 4 pixels high reading its 8 rows) to the texels the frame's pixels read, the last pixel's corner: the
            // strips are squeezed 2:1, and the window's last rows took the tile's row the frame never reads, its other
            // edge (thin lines along the title's Options and the LOAD screen's panels, under every row).
            auto rectangle = [](float p0, float p1, float size, float pixels, bool region, float &lo, float &hi)
            {
                const float t0 = p0 * size, t1 = p1 * size;
                float first, last;
                if (t0 <= t1 && region && pixels >= 1.0f)
                    first = std::floor(t0), last = std::floor(t0 + (t1 - t0) * (pixels - 1.0f) / pixels);
                else if (t0 <= t1)
                    first = std::floor(t0), last = std::ceil(t1 - 0.5f) - 1.0f;
                else
                    first = std::floor(t1 + 0.5f), last = std::floor(t0);
                last = std::max(first, last);
                lo = (first + 0.5f) / size;
                hi = (last + 0.5f) / size;
                if (hi <= lo)
                    hi = lo + 1e-6f; // (one texel: the renderer's bounds need hi > lo)
            };
            const bool leftA = a.x <= b.x, topA = a.y <= b.y;
            float bounds[4];
            rectangle(leftA ? va.u : vb.u, leftA ? vb.u : va.u, tw, std::fabs(b.x - a.x), wms == 3, bounds[0], bounds[2]);
            rectangle(topA ? va.v : vb.v, topA ? vb.v : va.v, th, std::fabs(b.y - a.y), wmt == 3, bounds[1], bounds[3]);
            if (gs.spriteHeld && std::equal(bounds, bounds + 4, m.uvBounds))
                return true;
            if (!gs.batch.empty())
            {
                flush();
                gs.batchOpen = true;
            }
            std::copy(bounds, bounds + 4, m.uvBounds);
            gs.spriteHeld = true;
            return true;
        }

        // A line (PRIM 1, 2): the GS lights one pixel per step along its longer axis, from the first end to the second (the
        // second's pixel left out), the pixel at the line there. Drawn as a quad one pixel thick across that axis: the
        // pixel at GS (x, y) covers [x, x + 1) x [y, y + 1) of the renderer's frame, the quad spans y .. y + 1 (x .. x + 1
        // for a steep line). (Left out, the title's Options and the LOAD screen's panels lost their rules: the line under a
        // panel's heading, the divider between its columns.)
        void line(GsVertex a, GsVertex b, bool flat)
        {
            if (flat)
                a.rgba = b.rgba;
            const bool wide = std::fabs(b.x - a.x) >= std::fabs(b.y - a.y);
            if (wide ? b.x == a.x : b.y == a.y)
                return;
            GsVertex a2 = a, b2 = b;
            (wide ? a2.y : a2.x) += 1.0f;
            (wide ? b2.y : b2.x) += 1.0f;
            triangle(a, b, a2);
            triangle(b, b2, a2);
        }

        // A vertex kick (XYZ2 / XYZF2; adc: XYZ3 / XYZF3, queued with no draw): the primitive assembled as the GS does.
        void kickVertex(uint32_t x, uint32_t y, uint32_t z, uint32_t fog, bool adc)
        {
            Gs &gs = g_gs;
            static const std::array<float, 256> kFog = []
            {
                std::array<float, 256> f{};
                for (int k = 0; k < 256; ++k)
                    f[k] = static_cast<float>(k) / 255.0f;
                return f;
            }();
            const GsVertex v{static_cast<float>(x) / 16.0f, static_cast<float>(y) / 16.0f, static_cast<float>(z), gs.s, gs.t, gs.q,
                             static_cast<float>(gs.uv & 0x3fff) / 16.0f, static_cast<float>((gs.uv >> 16) & 0x3fff) / 16.0f,
                             kFog[fog & 0xffu], gs.rgba};
            const auto queue = [&]
            {
                gs.madeFor[gs.queued] = 0;
                gs.queue[gs.queued++] = v;
            };
            const auto keep = [&](int to, int from) // (a strip's or a fan's vertex kept for the next triangle)
            {
                gs.queue[to] = gs.queue[from];
                gs.made[to] = gs.made[from];
                gs.madeFor[to] = gs.madeFor[from];
            };
            const bool flat = ((attributes() >> 3) & 1) == 0; // IIP 0: the last vertex's colour for the whole primitive
            switch (gs.prim & 7u)
            {
            case 3: // triangles
                queue();
                if (gs.queued == 3)
                {
                    if (!adc)
                        queuedTriangle(flat);
                    gs.queued = 0;
                }
                break;
            case 4: // strip
                if (gs.queued == 3)
                {
                    keep(0, 1);
                    keep(1, 2);
                    gs.queued = 2;
                }
                queue();
                if (gs.queued == 3 && !adc)
                    queuedTriangle(flat);
                break;
            case 5: // fan
                if (gs.queued == 3)
                {
                    keep(1, 2);
                    gs.queued = 2;
                }
                queue();
                if (gs.queued == 3 && !adc)
                    queuedTriangle(flat);
                break;
            case 6: // sprite: two corners
                queue();
                if (gs.queued == 2)
                {
                    if (!adc)
                    {
                        const GsVertex &a = gs.queue[0], &b = gs.queue[1];
                        GsVertex tl = a, tr = a, bl = a, br = b;
                        tr.x = b.x; tr.s = b.s; tr.u = b.u;
                        bl.y = b.y; bl.t = b.t; bl.v = b.v;
                        tl.rgba = tr.rgba = bl.rgba = b.rgba;
                        tl.z = tr.z = bl.z = b.z;
                        tl.q = tr.q = bl.q = br.q = b.q;
                        g_gs.inSprite = true;
                        g_gs.batchSprite = true;
                        holdToSprite(tl, br);
                        triangle(tl, tr, bl);
                        triangle(tr, br, bl);
                        g_gs.inSprite = false;
                    }
                    gs.queued = 0;
                }
                break;
            case 1: // lines
                queue();
                if (gs.queued == 2)
                {
                    if (!adc)
                        line(gs.queue[0], v, flat);
                    gs.queued = 0;
                }
                break;
            case 2: // line strip
                if (gs.queued == 2)
                {
                    gs.queue[0] = gs.queue[1];
                    gs.queued = 1;
                }
                queue();
                if (gs.queued == 2 && !adc)
                    line(gs.queue[0], v, flat);
                break;
            default: // points: not drawn yet
                gs.queued = 0;
                break;
            }
        }

        void setPrim(uint64_t value)
        {
            value &= 0x7ff;
            g_gs.changed |= value != g_gs.prim;
            g_gs.prim = value;
            g_gs.queued = 0;
        }

        void writeRegister(uint32_t reg, uint64_t value)
        {
            Gs &gs = g_gs;
            if (reg > 0x05 && reg != 0x0a && reg != 0x0c && reg != 0x0d) // (not a vertex's own: PRIM, RGBAQ, ST, UV, XYZ, FOG)
                gs.changed = true;
            switch (reg)
            {
            case 0x00: setPrim(value); break;
            case 0x01: gs.rgba = static_cast<uint32_t>(value); { const uint32_t q = static_cast<uint32_t>(value >> 32); std::memcpy(&gs.q, &q, 4); } break;
            case 0x02: { const uint32_t s = static_cast<uint32_t>(value), t = static_cast<uint32_t>(value >> 32); std::memcpy(&gs.s, &s, 4); std::memcpy(&gs.t, &t, 4); } break;
            case 0x03: gs.uv = static_cast<uint32_t>(value); break;
            case 0x04: kickVertex(value & 0xffff, (value >> 16) & 0xffff, (value >> 32) & 0xffffff, (value >> 56) & 0xff, false); break;
            case 0x05: kickVertex(value & 0xffff, (value >> 16) & 0xffff, static_cast<uint32_t>(value >> 32), gs.fog, false); break;
            case 0x06: case 0x07: // TEX0: its CLD may load the CLUT buffer (the open batch was decoded with the old one)
                gs.tex0[reg - 0x06] = value;
                if (bofdq::tex::loadClut(value))
                    flush();
                break;
            case 0x16: case 0x17: // TEX2: TEX0's palette fields (and PSM), a CLUT load as TEX0's
            {
                const uint64_t fields = 0x3full << 20 | ~0ull << 37;
                uint64_t &tex0 = gs.tex0[reg - 0x16];
                tex0 = (tex0 & ~fields) | (value & fields);
                if (bofdq::tex::loadClut(tex0))
                    flush();
                break;
            }
            case 0x1c: bofdq::tex::setTexclut(value); break;
            case 0x08: gs.clamp[0] = value; break;
            case 0x09: gs.clamp[1] = value; break;
            case 0x0a: gs.fog = static_cast<uint32_t>(value >> 56); break;
            case 0x0c: kickVertex(value & 0xffff, (value >> 16) & 0xffff, (value >> 32) & 0xffffff, (value >> 56) & 0xff, true); break;
            case 0x0d: kickVertex(value & 0xffff, (value >> 16) & 0xffff, static_cast<uint32_t>(value >> 32), gs.fog, true); break;
            case 0x14: gs.tex1[0] = value; break;
            case 0x15: gs.tex1[1] = value; break;
            case 0x18: gs.xyoffset[0] = value; break;
            case 0x19: gs.xyoffset[1] = value; break;
            case 0x1a: gs.prmodecont = value; break;
            case 0x1b: gs.prmode = value; break;
            case 0x3b: gs.texa = value; bofdq::tex::setTexa(value); break;
            case 0x3d: gs.fogcol = value; break;
            case 0x46: gs.colclamp = static_cast<uint32_t>(value & 1u); break;
            case 0x40: gs.scissor[0] = value; break;
            case 0x41: gs.scissor[1] = value; break;
            case 0x42: gs.alpha[0] = value; break;
            case 0x43: gs.alpha[1] = value; break;
            case 0x47: gs.test[0] = value; break;
            case 0x48: gs.test[1] = value; break;
            case 0x4c: gs.frame[0] = value; break;
            case 0x4d: gs.frame[1] = value; break;
            case 0x4e: gs.zbuf[0] = value; break;
            case 0x4f: gs.zbuf[1] = value; break;
            case 0x50: gs.bitbltbuf = value; break;
            case 0x51: gs.trxpos = value; break;
            case 0x52: gs.trxreg = value; break;
            case 0x53: // TRXDIR: host to local starts an IMAGE transfer; local to local copies between kept images
                imageCut(); // (the one before, if it ended short)
                gs.image.clear();
                gs.imaging = (value & 3) == 0;
                if ((value & 3) == 2)
                    flush(); // (as an upload: the draws before it used the old texels)
                if ((value & 3) == 2)
                {
                    // A frame buffer copied whole into the shadows' buffer's block (CT32, 512 x 224): the battles' entry
                    // copies the frame so far there, then reads it back over the frame, offset, as an eighth of each
                    // pixel (its blur). The frame is the renderer's, not in the GS memory: the copy is the renderer's
                    // own (the frame so far, or the last picture from another buffer) into the shadows' image.
                    const uint32_t sbp = static_cast<uint32_t>(gs.bitbltbuf) & 0x3fffu;
                    const uint32_t dbp = static_cast<uint32_t>(gs.bitbltbuf >> 32) & 0x3fffu;
                    const uint32_t spsm = static_cast<uint32_t>(gs.bitbltbuf >> 24) & 0x3fu;
                    const uint32_t w = static_cast<uint32_t>(gs.trxreg) & 0xfffu, h = static_cast<uint32_t>(gs.trxreg >> 32) & 0xfffu;
                    if (dbp == kShadowPage * 32u && spsm == 0 && (sbp == 0x0000u || sbp == 0x0700u || sbp == 0x0e00u) &&
                        (gs.trxpos & 0x07ff07ff07ff07ffull) == 0 && w == 512 && h == 224)
                    {
                        const uint32_t target = static_cast<uint32_t>(gs.frame[0] & 0x1ffu) * 32u;
                        g_pending.push_back(frameCopy(kShadowImage, sbp == target ? 0 : Material::kPreviousFrame, true));
                        gs.shadowDrawn = true;
                        gs.shadowW = 512.0f;
                        gs.shadowH = 224.0f;
                    }
                }
                if ((value & 3) == 2 && !bofdq::tex::copyLocal(gs.bitbltbuf, gs.trxpos, gs.trxreg) && trace())
                    std::printf("[bofdq:gs] local->local bitbltbuf %016llx trxpos %016llx trxreg %016llx not made\n",
                                (unsigned long long)gs.bitbltbuf, (unsigned long long)gs.trxpos, (unsigned long long)gs.trxreg);
                break;
            default: break; // TEXFLUSH, MIPTBP, DIMX, DTHE, PABE, FBA, SIGNAL, FINISH, LABEL...
            }
        }

        // A GIF path's packet state: a packet goes on across transfers (a VIF1 DIRECT's IMAGE tag, its texels in the
        // DIRECTs after it), as the GIF keeps it.
        struct GifPath
        {
            uint64_t tag[2] = {};
            uint32_t total = 0, k = 0, nreg = 16, flg = 0;
            bool inPacket = false;
        };
        GifPath g_path1, g_path2, g_path3; // VU1 XGKICK (PATH1); VIF1 DIRECT (PATH2); the GIF channel (PATH3)

        void packedRegister(uint32_t reg, const uint64_t q[2])
        {
            Gs &gs = g_gs;
            const uint32_t w0 = static_cast<uint32_t>(q[0]), w1 = static_cast<uint32_t>(q[0] >> 32);
            const uint32_t w2 = static_cast<uint32_t>(q[1]), w3 = static_cast<uint32_t>(q[1] >> 32);
            switch (reg)
            {
            case 0x0: setPrim(q[0]); break;
            case 0x1: gs.rgba = (w0 & 0xff) | (w1 & 0xff) << 8 | (w2 & 0xff) << 16 | (w3 & 0xff) << 24; break;
            case 0x2: std::memcpy(&gs.s, &w0, 4); std::memcpy(&gs.t, &w1, 4); std::memcpy(&gs.q, &w2, 4); break;
            case 0x3: gs.uv = (w0 & 0x3fff) | (w1 & 0x3fff) << 16; break;
            case 0x4: kickVertex(w0 & 0xffff, w1 & 0xffff, (w2 >> 4) & 0xffffff, (w3 >> 4) & 0xff, (w3 >> 15) & 1); break;
            case 0x5: kickVertex(w0 & 0xffff, w1 & 0xffff, w2, gs.fog, (w3 >> 15) & 1); break;
            case 0xa: gs.fog = (w3 >> 4) & 0xff; break;
            case 0xc: kickVertex(w0 & 0xffff, w1 & 0xffff, (w2 >> 4) & 0xffffff, (w3 >> 4) & 0xff, true); break;
            case 0xd: kickVertex(w0 & 0xffff, w1 & 0xffff, w2, gs.fog, true); break;
            case 0xe: writeRegister(w2 & 0xff, q[0]); break;
            case 0xf: break;
            default: writeRegister(reg, q[0]); break;
            }
        }

        void imageData(const uint8_t *data, size_t qwords)
        {
            Gs &gs = g_gs;
            if (!gs.imaging || !qwords)
                return;
            gs.imageShort = false; // (the transfer goes on)
            const uint32_t psm = (gs.bitbltbuf >> 56) & 0x3f;
            const uint32_t bpp = psm == 0 ? 32 : psm == 1 ? 24 : (psm == 2 || psm == 0xa) ? 16 : psm == 0x13 ? 8 : psm == 0x14 ? 4 : 32;
            const uint64_t need = ((gs.trxreg & 0xfff) * ((gs.trxreg >> 32) & 0xfff) * bpp + 7) / 8;
            const uint64_t left = need > gs.image.size() ? (need - gs.image.size() + 15) / 16 : 1; // (what follows is dropped)
            gs.image.insert(gs.image.end(), data, data + std::min<uint64_t>(left, qwords) * 16);
            if (gs.image.size() >= need) // the rectangle complete: kept as an upload
            {
                keepImage(gs.trxreg);
                gs.imaging = false;
                gs.image.clear();
            }
        }

        void usePath(const GifPath &p)
        {
            const int path = &p == &g_path1 ? 1 : &p == &g_path2 ? 2 : 3;
            g_gs.changed |= path != g_gs.path;
            g_gs.path = path;
        }
        void usePlace(const Placed &place)
        {
            g_gs.changed |= !(place == g_gs.place);
            g_gs.place = place;
        }

        void endPacket(GifPath &p)
        {
            p.inPacket = false;
            if (p.flg >= 2 && g_gs.imaging && !g_gs.image.empty())
                g_gs.imageShort = true; // (the rectangle not whole yet: kept as it is unless more comes first)
        }

        // One qword through a GIF path: a tag, or the next item of the packet it opened (PACKED, REGLIST, IMAGE).
        void gifQword(GifPath &p, const uint64_t q[2])
        {
            usePath(p);
            if (!p.inPacket)
            {
                p.tag[0] = q[0];
                p.tag[1] = q[1];
                const uint32_t nloop = q[0] & 0x7fff;
                p.flg = (q[0] >> 58) & 3;
                p.nreg = (q[0] >> 60) & 15;
                if (!p.nreg)
                    p.nreg = 16;
                if (((q[0] >> 46) & 1) && p.flg == 0)
                    setPrim((q[0] >> 47) & 0x7ff);
                p.total = p.flg == 0 ? nloop * p.nreg : p.flg == 1 ? (nloop * p.nreg + 1) / 2 : nloop;
                p.k = 0;
                p.inPacket = p.total != 0;
                return;
            }
            if (p.flg == 0)
                packedRegister((p.tag[1] >> (4 * (p.k % p.nreg))) & 15, q);
            else if (p.flg == 1)
            {
                const uint32_t words = p.total * 2, first = 2 * p.k;
                const uint32_t items = (p.tag[0] & 0x7fff) * p.nreg;
                writeRegister((p.tag[1] >> (4 * (first % p.nreg))) & 15, q[0]);
                if (first + 1 < items)
                    writeRegister((p.tag[1] >> (4 * ((first + 1) % p.nreg))) & 15, q[1]);
                (void)words;
            }
            else
                imageData(reinterpret_cast<const uint8_t *>(q), 1);
            if (++p.k >= p.total)
                endPacket(p);
        }

        // A run of qwords through a GIF path: as gifQword each, a PACKED or IMAGE packet's read together.
        void gifRun(GifPath &p, const uint8_t *data, size_t qwords)
        {
            usePath(p);
            while (qwords)
            {
                uint64_t q[2];
                if (!p.inPacket || p.flg == 1)
                {
                    std::memcpy(q, data, 16);
                    gifQword(p, q);
                    data += 16;
                    --qwords;
                    continue;
                }
                const uint32_t n = static_cast<uint32_t>(std::min<size_t>(qwords, p.total - p.k));
                if (p.flg == 0)
                {
                    const uint64_t registers = p.tag[1];
                    const uint32_t nreg = p.nreg;
                    uint32_t at = p.k % nreg;
                    for (uint32_t k = 0; k < n; ++k)
                    {
                        std::memcpy(q, data + 16 * static_cast<size_t>(k), 16);
                        packedRegister((registers >> (4 * at)) & 15, q);
                        if (++at == nreg)
                            at = 0;
                    }
                }
                else
                    imageData(data, n);
                data += 16 * static_cast<size_t>(n);
                qwords -= n;
                if ((p.k += n) >= p.total)
                    endPacket(p);
            }
        }

        const uint8_t *qwordAt(uint8_t *ram, uint8_t *spr, uint32_t address)
        {
            return (address & 0x80000000u) ? spr + (address & 0x3ff0u) : ram + (address & 0x1fffff0u);
        }

        // A source chain's tags and data in transfer order: (the tag's words), (address, data, qwords: in runs).
        template <typename Tag, typename Data>
        void walkChain(uint8_t *ram, uint8_t *spr, uint32_t tagAddress, Tag onTag, Data onData)
        {
            uint32_t stack[2] = {}, depth = 0, at = tagAddress;
            auto data = [&](uint32_t address, uint32_t qwc)
            {
                for (uint32_t k = 0; k < qwc;)
                {
                    const uint32_t from = address + 16 * k;
                    const uint32_t end = (from & 0x80000000u) ? 0x4000u - (from & 0x3ff0u) : 0x2000000u - (from & 0x1fffff0u);
                    const uint32_t run = std::min(qwc - k, end / 16); // (up to the memory's end, where the address wraps)
                    onData(from, qwordAt(ram, spr, from), run);
                    k += run;
                }
            };
            for (int guard = 0; guard < 1 << 16; ++guard)
            {
                uint32_t t[4];
                std::memcpy(t, qwordAt(ram, spr, at), 16);
                const uint32_t qwc = t[0] & 0xffff, id = (t[0] >> 28) & 7, addr = t[1];
                onTag(t);
                bool end = false;
                switch (id)
                {
                case 0: data(addr, qwc); end = true; break;                       // refe
                case 1: data(at + 16, qwc); at += 16 + 16 * qwc; break;            // cnt
                case 2: data(at + 16, qwc); at = addr; break;                      // next
                case 3: case 4: data(addr, qwc); at += 16; break;                  // ref, refs
                case 5:                                                            // call
                    data(at + 16, qwc);
                    if (depth < 2)
                        stack[depth++] = at + 16 + 16 * qwc;
                    at = addr;
                    break;
                case 6:                                                            // ret
                    data(at + 16, qwc);
                    if (depth)
                        at = stack[--depth];
                    else
                        end = true;
                    break;
                default: data(at + 16, qwc); end = true; break;                    // end
                }
                if (end)
                    break;
            }
        }

        // The place (bofdq_gs.h) of a qword of the packets, noted with the words it is copied to (the drawing list refers
        // to the 2D's packets by address: the qword's own address tells).
        void cutPlace(uint32_t address, size_t word, std::vector<PlaceCut> &cuts)
        {
            Placed placed;
            const uint32_t at = address & 0x1fffff0u;
            if (!g_places.empty() && !(address & 0x80000000u) && at >= kSceneBuffers && at < kPacketBuffers + 2 * kPacketBuffer)
            {
                for (const PlaceMark &m : g_places)
                    if (at >= m.start && at < m.end)
                    {
                        placed = m.placed;
                        break;
                    }
            }
            if (!(placed == (cuts.empty() ? Placed{} : cuts.back().placed)))
                cuts.push_back({word, placed});
        }
        // A run of a chain's data copied to `w`, its places noted.
        void copyRun(uint32_t address, const uint8_t *data, uint32_t qwords, std::vector<uint32_t> &w, std::vector<PlaceCut> &cuts)
        {
            const uint32_t at = address & 0x1fffff0u;
            if (!g_places.empty() && !(address & 0x80000000u) && at + 16 * qwords > kSceneBuffers && at < kPacketBuffers + 2 * kPacketBuffer)
                for (uint32_t k = 0; k < qwords; ++k)
                    cutPlace(address + 16 * k, w.size() + 4 * static_cast<size_t>(k), cuts);
            else if (qwords)
                cutPlace(address, w.size(), cuts); // (none: the same for them all)
            const uint32_t *words = reinterpret_cast<const uint32_t *>(data);
            w.insert(w.end(), words, words + 4 * static_cast<size_t>(qwords));
        }
        // ...and taken up as the words are read (the drawing's): the next cut not yet reached.
        template <typename Use>
        void takePlace(const std::vector<PlaceCut> &cuts, size_t &next, size_t word, Use use)
        {
            for (; next < cuts.size() && cuts[next].word <= word; ++next)
                use(cuts[next].placed);
        }

        // ---- The GIF streams from VU1's thread to the drawing's ----
        // What a VIF1 chain sends to the GIF, in order: PATH1's runs (XGKICK's, copied: VU1's memory changes at once),
        // PATH2's (DIRECT's, in the chain's own words), the places taken up.
        struct Stream
        {
            struct Part
            {
                uint8_t path = 0;   // 1, 2; 0: a place
                Placed placed;
                size_t at = 0;      // path 1: in `kicked`, path 2: in the chain's words
                size_t qwords = 0;
            };
            std::vector<Part> parts;
            std::vector<uint8_t> kicked;
        };
        constexpr size_t kStreamBytes = 64 * 1024; // handed over at about this much, the drawing under way meanwhile
        std::mutex g_spareStreamsLock;
        std::vector<std::shared_ptr<Stream>> g_spareStreams;
        std::shared_ptr<Stream> g_stream; // the one being made (VU1's thread; null: the drawing's own thread reads at once)
        std::shared_ptr<std::vector<uint32_t>> g_streamWords; // its chain's words

        void openStream()
        {
            std::lock_guard<std::mutex> lock(g_spareStreamsLock);
            if (g_spareStreams.empty())
                g_stream = std::make_shared<Stream>();
            else
            {
                g_stream = std::move(g_spareStreams.back());
                g_spareStreams.pop_back();
            }
        }
        void sendStream()
        {
            give(g_worker, [stream = std::move(g_stream), words = g_streamWords]
                 {
                     for (const Stream::Part &part : stream->parts)
                         if (part.path == 1)
                             gifRun(g_path1, stream->kicked.data() + part.at, part.qwords);
                         else if (part.path == 2)
                             gifRun(g_path2, reinterpret_cast<const uint8_t *>(words->data() + part.at), part.qwords);
                         else
                             usePlace(part.placed);
                     stream->parts.clear();
                     stream->kicked.clear();
                     std::lock_guard<std::mutex> lock(g_spareStreamsLock);
                     if (g_spareStreams.size() < 64)
                         g_spareStreams.push_back(stream);
                 });
            g_stream = nullptr;
        }

        // XGKICK's qwords, DIRECT's (at word `at` of its chain), a place: to the stream, or read at once.
        void kicked(const uint8_t *data, size_t qwords)
        {
            if (!g_stream)
            {
                gifRun(g_path1, data, qwords);
                return;
            }
            Stream &s = *g_stream;
            if (!s.parts.empty() && s.parts.back().path == 1)
                s.parts.back().qwords += qwords;
            else
                s.parts.push_back({1, {}, s.kicked.size(), qwords});
            s.kicked.insert(s.kicked.end(), data, data + 16 * qwords);
            if (s.kicked.size() >= kStreamBytes)
            {
                sendStream();
                openStream();
            }
        }
        void direct(const std::vector<uint32_t> &w, size_t at, size_t qwords)
        {
            if (g_stream)
                g_stream->parts.push_back({2, {}, at, qwords});
            else
                gifRun(g_path2, reinterpret_cast<const uint8_t *>(w.data() + at), qwords);
        }
        void place(const Placed &placed)
        {
            if (g_stream)
                g_stream->parts.push_back({0, placed, 0, 0});
            else
                usePlace(placed);
        }

        // A chain to the GIF (PATH3): its data, one GIF stream.
        // Its qwords copied out of EE memory (the game thread's part)...
        void readGifChain(uint8_t *ram, uint8_t *spr, uint32_t tag, std::vector<uint32_t> &w, std::vector<PlaceCut> &cuts)
        {
            walkChain(ram, spr, tag, [](const uint32_t *) {},
                      [&](uint32_t address, const uint8_t *data, uint32_t qwords) { copyRun(address, data, qwords, w, cuts); });
        }
        // ...and read (the drawing's).
        void runGifChain(const std::vector<uint32_t> &w, const std::vector<PlaceCut> &cuts)
        {
            size_t cut = 0;
            for (size_t i = 0; i + 4 <= w.size(); i += 4)
            {
                takePlace(cuts, cut, i, usePlace);
                uint64_t q[2];
                std::memcpy(q, w.data() + i, 16);
                gifQword(g_path3, q);
            }
            usePlace({});
        }

        // A chain to VIF1 (TTE: each tag's upper two words are VIF codes): the codes followed, DIRECT packets drawn.
        // The stream as words, each tag's two VIF words in their place (words 2 and 3 of a qword) so DIRECT's data stays
        // qword-aligned: copied out of EE memory (the game thread's part)...
        void readVifChain(uint8_t *ram, uint8_t *spr, uint32_t tag, std::vector<uint32_t> &w, std::vector<PlaceCut> &cuts)
        {
            walkChain(
                ram, spr, tag,
                [&](const uint32_t *t)
                {
                    const uint32_t q[4] = {0, 0, t[2], t[3]};
                    w.insert(w.end(), q, q + 4);
                },
                [&](uint32_t address, const uint8_t *data, uint32_t qwords) { copyRun(address, data, qwords, w, cuts); });
        }
        // ...then followed (VU1's thread, or the drawing's).
        void runVifChain(const std::vector<uint32_t> &w, const std::vector<PlaceCut> &cuts)
        {
            size_t i = 2, cut = 0; // (the first tag's VIF words)
            while (i < w.size())
            {
                takePlace(cuts, cut, i, place);
                const uint32_t code = w[i];
                const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
                if (cmd != 0x50 && cmd != 0x51)
                {
                    // VU1's commands (UNPACK, MPG, MSCAL / MSCNT, the cycle, mask, row and buffer registers):
                    // runtime/bofdq_vu1.cpp, its programs' packets back here as PATH1.
                    i = bofdq::vu1::command(w.data(), i, w.size());
                    continue;
                }
                ++i;
                // DIRECT, DIRECTHL: a GIF stream of imm qwords (0: 65536)
                i = (i + 3) & ~size_t(3);
                const uint32_t qwc = imm ? imm : 0x10000;
                const uint32_t have = static_cast<uint32_t>(std::min<size_t>(qwc, (w.size() - i) / 4));
                const size_t start = i;
                for (uint32_t k = 0; k < have;) // (in runs up to the next place)
                {
                    takePlace(cuts, cut, start + 4 * k, place);
                    const uint32_t next = cut < cuts.size() ? static_cast<uint32_t>(std::min<size_t>(have, (cuts[cut].word - start + 3) / 4)) : have;
                    direct(w, start + 4 * static_cast<size_t>(k), next - k);
                    k = next;
                }
                i += static_cast<size_t>(qwc) * 4;
            }
            place({});
        }

        // sceDmaSend(chan, tag): the chain read natively, then the engine's libdma completes the transfer (its handlers).
        void dmaSend(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t channel = ctx->r[4].uw[0], tag = ctx->r[5].uw[0];
            if (channel == kVif1Channel || channel == kGifChannel)
            {
                auto words = std::make_shared<std::vector<uint32_t>>(takeBuffer());
                std::vector<PlaceCut> cuts;
                const bool vif = channel == kVif1Channel;
                if (vif)
                    readVifChain(ram, bozo::port::scratchpad(rt), tag, *words, cuts);
                else
                    readGifChain(ram, bozo::port::scratchpad(rt), tag, *words, cuts);
                if (vif && g_programs)
                {
                    give(g_programs, [words, cuts = std::move(cuts)]
                         {
                             give(g_worker, [] { ++g_gs.sends; });
                             g_streamWords = words;
                             openStream();
                             runVifChain(*words, cuts);
                             sendStream();
                             g_streamWords = nullptr;
                             give(g_worker, [words] { giveBuffer(std::move(*words)); });
                         });
                }
                else
                    postJob([words, vif, cuts = std::move(cuts)]
                         {
                             ++g_gs.sends;
                             if (vif)
                                 runVifChain(*words, cuts);
                             else
                                 runGifChain(*words, cuts);
                             giveBuffer(std::move(*words));
                         });
            }
            else if (trace())
                std::printf("[bofdq:gs] sceDmaSend channel %08x tag %08x from %x: not read\n", channel, tag, ctx->r[31].uw[0]);
            bozo::port::callLibrary(rt, ctx, kSceDmaSend);
        }

        bool g_open = false;

        // sceGsSyncV(mode): the frame the game sent is published, then the frame ends (BozoEngine's sceGsSyncV gives the
        // field's parity).
        // The main loop's call (0x124940) keeps the parity (gp - 0x6d74), from which the next frame's half line is made:
        // 0x96dde8 = parity ^ 1 ^ 0x96dde6. On an odd field the game moves some of its drawing half a line down, for the
        // TV's interlace: the characters' shadows (0x13d39c: their pass's XYZ, not its UVs), a few 2D sprites, the draw
        // environment's XYOFFSET, the projection's centre (0x13f130: 2048.5). The port shows whole frames, so that half
        // line was a jitter: every other frame the shadows' edge at the characters' feet moved a line and back (issue 8,
        // the soldier standing by the door at T008). That call is answered as the field without the half line.
        constexpr uint32_t kMainSyncVReturn = 0x124948, kHalfLineMode = 0x96dde6;
        void syncV(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t ra = ctx->r[31].uw[0];
            if (g_worker)
            {
                // The frame published on the drawing thread; the game goes on once the one before it is out.
                uint64_t frame;
                {
                    std::lock_guard<std::mutex> lock(g_worker->m);
                    frame = ++g_worker->posted;
                }
                const float view = g_camera.load(std::memory_order_relaxed);
                postJob([view]
                     {
                         publishFrame(view);
                         std::lock_guard<std::mutex> lock(g_worker->m);
                         ++g_worker->published;
                     });
                std::unique_lock<std::mutex> lock(g_worker->m);
                g_worker->done.wait(lock, [&] { return g_worker->published + 1 >= frame; });
            }
            else
                publishFrame(g_camera.load(std::memory_order_relaxed));
            bozo::port::frameEnd(rt, ctx);
            bozo::port::callLibrary(rt, ctx, kSceGsSyncV);
            if (ra == kMainSyncVReturn)
                ctx->r[2].ud[0] = 1u ^ (ram[kHalfLineMode] & 1u);
        }
    } // namespace

    void queueDraw(const Material &material, const Vertex *vertices, uint32_t count,
                   std::shared_ptr<const bozo::render::Texture> texture)
    {
        sync();
        flush();
        const bozo::render::Screen s = screen();
        g_pending.push_back({{s.originX, s.originY, s.originX + s.width, s.originY + s.height}, material,
                             std::vector<Vertex>(vertices, vertices + count), std::move(texture)});
    }

    void publish()
    {
        sync();
        publishFrame();
    }

    void publishFrame(float view)
    {
        imageCut(); // (a transfer that ended short: its rows kept by the frame's end)
        flush();
        // Its shape: a movie's (the port's own draws, path 0) 4:3, a frame with 3D its view's (the game keeps a view across
        // a change of the option, a battle's entry), another the option's; its 2D adapted to a wider picture.
        const auto has = [](auto test) { return std::any_of(g_pending.begin(), g_pending.end(), test); };
        const bool scene = has([](const PendingDraw &d) { return d.path == 1; });
        const float aspect = has([](const PendingDraw &d) { return d.path == 0; }) ? 0.0f : scene ? view : widescreenAspect();
        if (aspect > 0.0f)
            adaptHud(g_pending, screen(), scene, aspect);
        if (aspect != g_shown)
        {
            if (trace() || std::getenv("BOFDQ_WIDESCREEN"))
                std::printf("[bofdq:gs] frame %llu: shape %.4f\n", (unsigned long long)g_frames, aspect > 0.0f ? aspect : 4.0f / 3.0f);
            if (widescreenShown)
                widescreenShown(aspect);
            g_shown = aspect;
        }
        // BOFDQ_GSMEM_AT=<frame>: the texture store at that frame to BOFDQ_GSMEM_FILE (default bofdq_gsmem.bin).
        static const long long gsmemAt = [] { const char *e = std::getenv("BOFDQ_GSMEM_AT"); return e ? std::atoll(e) : -1LL; }();
        if (static_cast<long long>(g_frames) == gsmemAt)
        {
            const char *file = std::getenv("BOFDQ_GSMEM_FILE");
            bofdq::tex::dumpMemory(file ? file : "bofdq_gsmem.bin");
        }
        auto &r = bozo::render::Renderer::instance();
        const bozo::render::Screen s = screen();
        if (!g_open)
            r.beginFrame(s);
        static const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        // BOFDQ_DRAW_AT=<frame>: that frame's draws (material, extent, first colour, texture) on stdout.
        static const long long drawAt = [] { const char *e = std::getenv("BOFDQ_DRAW_AT"); return e ? std::atoll(e) : -1LL; }();
        if (static_cast<long long>(g_frames) == drawAt)
            for (const PendingDraw &d : g_pending)
            {
                float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
                for (const Vertex &v : d.vertices)
                    x0 = std::min(x0, v.x), x1 = std::max(x1, v.x), y0 = std::min(y0, v.y), y1 = std::max(y1, v.y);
                uint64_t alpha = 0;
                uint32_t maxAlpha = 0;
                if (d.texture)
                    for (uint32_t t : d.texture->rgba)
                        alpha += t >> 24, maxAlpha = std::max(maxAlpha, t >> 24);
                const Material &m = d.material;
                std::printf("[bofdq:draw] %s tex0 %016llx gs %d abcd %d%d%d%d fix %02x atest %d/%d/%02x ztest %d zw %d mask %x "
                            "near %d clamp %d%d region %llx bounds %.4f,%.4f-%.4f,%.4f fbp %x path %d spr %d clip %.0f,%.0f-%.0f,%.0f: %zu vertices (%.1f,%.1f)-(%.1f,%.1f) z %.0f uv %.3f,%.3f rgba %08x; texture %ux%u mean alpha %llu max %02x\n",
                            m.textured ? "textured" : "flat", (unsigned long long)m.tex0, m.gsBlend ? 1 : 0, m.blendA, m.blendB,
                            m.blendC, m.blendD, m.blendFix, m.alphaTest ? 1 : 0, static_cast<int>(m.alphaFunc), m.alphaRef,
                            m.depthTest ? 1 : 0, m.depthWrite ? 1 : 0, m.colourMask, m.nearest ? 1 : 0, m.clampU ? 1 : 0, m.clampV ? 1 : 0, (unsigned long long)m.region, m.uvBounds[0], m.uvBounds[1], m.uvBounds[2], m.uvBounds[3],
                            static_cast<unsigned>(d.frame & 0x1ffu), d.path, d.sprite ? 1 : 0, d.clip[0], d.clip[1], d.clip[2], d.clip[3],
                            d.vertices.size(), x0, y0, x1, y1, d.vertices.empty() ? 0.0f : d.vertices[0].z,
                            d.vertices.empty() ? 0.0f : d.vertices[0].u, d.vertices.empty() ? 0.0f : d.vertices[0].v,
                            d.vertices.empty() ? 0u : d.vertices[0].rgba, d.texture ? d.texture->width : 0,
                            d.texture ? d.texture->height : 0,
                            (unsigned long long)(d.texture && !d.texture->rgba.empty() ? alpha / d.texture->rgba.size() : 0), maxAlpha);
                static const bool verts = std::getenv("BOFDQ_DRAW_VERTS") != nullptr;
                if (verts)
                    for (const Vertex &v : d.vertices)
                        std::printf("[bofdq:draw]   (%.2f, %.2f, %.0f) uv %.4f %.4f q %.3f rgba %08x fog %.3f%s\n", v.x, v.y, v.z, v.u, v.v, v.q, v.rgba, v.fog, d.material.fog ? " (FGE)" : "");
            }
        // BOFDQ_DRAW_SUM=<file>: a line a frame, the draws' count and a hash of all they hold (registers, vertices, texels):
        // two builds that draw the same write the same file.
        static std::FILE *const sums = [] { const char *e = std::getenv("BOFDQ_DRAW_SUM"); return e ? std::fopen(e, "w") : nullptr; }();
        if (sums)
        {
            uint64_t h = 0;
            const auto add = [&](const auto &v) { h = bozo::hash::xxh64(&v, sizeof v, h); };
            for (const PendingDraw &d : g_pending)
            {
                const Material &m = d.material;
                add(d.clip), add(d.frame), add(d.path), add(d.sprite), add(m.tex0), add(m.region), add(m.uvBounds), add(m.blend), add(m.alphaFunc);
                add(m.textureFunction), add(m.destinationAlpha), add(m.targetWidth), add(m.targetHeight), add(m.fogColour);
                const uint8_t rest[] = {m.textured, m.textureAlpha, m.useQ, m.nearest, m.clampU, m.clampV, m.alphaWeightedFilter, m.gsBlend,
                                        m.blendA, m.blendB, m.blendC, m.blendD, m.blendFix, m.alphaTest, m.alphaRef, m.depthTest, m.depthGreater,
                                        m.depthWrite, m.frameDepth, m.fromFrame, m.source, m.target, static_cast<uint8_t>(m.colourMask),
                                        m.directColour, m.frameAlpha, m.fog};
                add(rest);
                h = bozo::hash::xxh64(d.vertices.data(), d.vertices.size() * sizeof(Vertex), h);
                if (d.texture)
                    add(d.texture->width), h = bozo::hash::xxh64(d.texture->rgba.data(), d.texture->rgba.size() * 4, h);
            }
            std::fprintf(sums, "%llu %zu %016llx\n", (unsigned long long)g_frames, g_pending.size(), (unsigned long long)h);
            std::fflush(sums);
        }
        // BOFDQ_SKIP_DRAWS=a-b[,c-d]: the frame's draws a..b (1-based, as BOFDQ_DRAW_AT lists them) left out: what each
        // pass contributes.
        static const std::vector<std::pair<size_t, size_t>> skips = []
        {
            std::vector<std::pair<size_t, size_t>> out;
            if (const char *e = std::getenv("BOFDQ_SKIP_DRAWS"))
                for (const char *p = e; *p;)
                {
                    char *end = nullptr;
                    const size_t a = std::strtoull(p, &end, 10);
                    size_t b = a;
                    if (*end == '-')
                        b = std::strtoull(end + 1, &end, 10);
                    out.emplace_back(a, b);
                    p = *end == ',' ? end + 1 : end;
                    if (end == p && *p)
                        break;
                }
            return out;
        }();
        // The frame's alpha set to 0x80 before its draws (alpha only): what the destination alpha test (the characters'
        // outlines) sees where the game's draws leave the alpha alone (the room: colour only).
        {
            Material a;
            a.textured = false;
            a.directColour = true;
            a.depthTest = a.depthWrite = false;
            a.blend = Material::Blend::Opaque;
            a.colourMask = 8;
            const float xs[6] = {0, 1, 0, 1, 1, 0}, ys[6] = {0, 0, 1, 0, 1, 1};
            Vertex quad[6];
            for (int i = 0; i < 6; ++i)
            {
                quad[i].x = s.originX + xs[i] * s.width;
                quad[i].y = s.originY + ys[i] * s.height;
                quad[i].rgba = 0x80000000u;
            }
            r.clearClip();
            r.draw(a, kIdentity, quad, 6, nullptr);
        }
        size_t drawIndex = 0;
        for (PendingDraw &d : g_pending)
        {
            ++drawIndex;
            if (std::any_of(skips.begin(), skips.end(), [&](const auto &s) { return drawIndex >= s.first && drawIndex <= s.second; }))
                continue;
            r.setClip(d.clip[0], d.clip[1], d.clip[2], d.clip[3]);
            r.draw(d.material, kIdentity, d.vertices.data(), static_cast<uint32_t>(d.vertices.size()), d.texture);
        }
        r.clearClip();
        r.endFrame();
        uint64_t vu1Calls = 0, vu1Kicks = 0, vu1Unknown = 0;
        bofdq::vu1::frameStats(vu1Calls, vu1Kicks, vu1Unknown);
        if (trace() && (trace() >= 2 || g_frames % 60 == 0))
            std::printf("[bofdq:gs] frame %llu: %llu sends, %zu draws, %llu triangles, %llu missing textures, %llu uploads, "
                        "%llu VU1 programs run (%llu not translated), %llu kicks\n",
                        (unsigned long long)g_frames, (unsigned long long)g_gs.sends, g_pending.size(),
                        (unsigned long long)g_gs.triangles, (unsigned long long)g_gs.missingTextures,
                        (unsigned long long)g_gs.uploads, (unsigned long long)vu1Calls, (unsigned long long)vu1Unknown,
                        (unsigned long long)vu1Kicks);
        for (PendingDraw &d : g_pending)
            if (d.vertices.capacity() && d.vertices.capacity() <= 4096 && g_spareVertices.size() < 256) // (32 MB at most)
                g_spareVertices.push_back(std::move(d.vertices));
        g_pending.clear();
        g_gs.sends = g_gs.triangles = g_gs.batches = g_gs.missingTextures = g_gs.uploads = 0;
        ++g_frames;
        r.beginFrame(s);
        g_open = true;
    }

    void install(bozo::port::Registry &registry)
    {
        auto &r = bozo::render::Renderer::instance();
        r.setEnabled(true);
        r.setPresentsAlone(true); // the window shows the port's frame
        r.setClearColour(0);
        // The GS's own colour arithmetic: texel x colour / 128, fog and the image passes truncated to bytes, a pass blended
        // from the frame's copies in bytes. Exact (the default) the picture is about a level brighter everywhere, and the
        // battles' entry keeps its red: the GS's copies and blur each lose their fraction (floor), so R dims 20 to 8 over
        // the entry as PCSX2's software renderer draws it. Against PCSX2, legs 05 and 08: every picture as close or
        // closer (blurred difference 2.14 to 1.24, 3.15 to 2.39).
        // With it, the engine (0.7.32 on) blends by an alpha above 0x80 (the title's logo: texels to 0xC8) as the GS does,
        // (Cs - Cd) x As + Cd with As to 1.99, where the GPU's blender held it to 1.0 (the logo 10 levels dimmer).
        r.setGsArithmetic(true);
        r.beginFrame(screen());
        g_open = true;
        registry.registerFunction(kSceDmaSend, dmaSend);
        bofdq::vu1::setGifSink(kicked);
        registry.registerFunction(kSceGsSyncV, syncV);
        bofdq::tex::install(registry);
        bofdq::movie::install(registry);
        startWorker();
        if (g_worker)
            std::printf("[bofdq:gs] the drawing on %s (BOFDQ_GS_THREAD=0: on the game thread)\n", g_programs ? "two threads of its own" : "a thread of its own");
    }
} // namespace bofdq::gs
