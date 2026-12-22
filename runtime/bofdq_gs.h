// Breath of Fire: Dragon Quarter's drawing: the GS packets the game builds and sends (runtime/bofdq_gs.cpp) read into
// the native renderer's draws, and the textures it uploads (runtime/bofdq_tex.cpp).
#pragma once
#include "bozo/port.h"
#include "bozo/render/renderer.h"
#include "bozo/render/texture.h"
#include "bozo/state.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

namespace bofdq::tex
{
    // The texture a GS TEX0 value names, decoded from the uploads (nullptr: its texels were never uploaded).
    std::shared_ptr<const bozo::render::Texture> fromTex0(uint64_t tex0);
    // A GIF IMAGE transfer to local memory (the registers BITBLTBUF, TRXPOS, TRXREG set before it), kept as an upload.
    void upload(uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg, const uint8_t *texels, size_t bytes);
    // A GIF local-to-local transfer (TRXDIR 2) between two kept images of the same format. False when it could not be made.
    bool copyLocal(uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg);
    // A GS-to-host transfer (TRXDIR 1) from the store: w x h pixels at (x, y) of the buffer at sbp, sbw wide, into out
    // packed as the transfer sends them (rows of w; 16-bit pixels two bytes, 24-bit three, 32-bit four). The colour
    // formats only; false for another or when out is too small.
    bool download(uint32_t sbp, uint32_t sbw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t *out,
                  size_t bytes);
    // TEXA as the game last wrote it (the alpha of 16- and 24-bit texels and palettes).
    void setTexa(uint64_t texa);
    // TEXCLUT as the game last wrote it (a CSM2 palette's place).
    void setTexclut(uint64_t texclut);
    // A TEX0 (or TEX2) write: the palette loaded into the GS's CLUT buffer when its CLD asks for it. True when loaded.
    bool loadClut(uint64_t tex0);
    // The texture store (4 MB, laid out as the GS's local memory) written to a file: BOFDQ_GSMEM_AT=<frame>.
    void dumpMemory(const char *path);
    // The uploads in save states; the decoded textures are dropped on a load.
    void state(bozo::state::Archive &a);
    void install(bozo::port::Registry &registry);
} // namespace bofdq::tex

namespace bofdq::gs
{
    // sceDmaSend's chains (VIF1: Ot_draw's ordering table; GIF: gif_dma_reset's) read natively, the frame published at
    // sceGsSyncV (vsync_wait, the end of main's loop).
    void install(bozo::port::Registry &registry);
    // A draw of the port's own, in the frame's primitive coordinates (screen()), after the game's draws of the frame.
    void queueDraw(const bozo::render::Material &material, const bozo::render::Vertex *vertices, uint32_t count,
                   std::shared_ptr<const bozo::render::Texture> texture);
    // The frame's draws to the renderer, the frame presented (sceGsSyncV, or a movie's vblank while the game sleeps).
    void publish();
    bozo::render::Screen screen();
    // The drawing thread's work so far finished (nothing when the drawing is on the game thread): before the game
    // thread reads or changes the drawing's state (the texture store, VU1's, the renderer's frame).
    void sync();
    // A job for the drawing thread, after what is queued (done now when the drawing is on the game thread).
    void post(std::function<void()> job);

    // Widescreen (the Video tab's, or BOFDQ_WIDESCREEN=1 for 16:9, =21:9 or any W:H): Scr_view_cam_matrix's view widened
    // (bofdq_port.cpp's native sites) to the picture's shape, and a frame whose 3D drew with it shown in that shape with
    // the game's 2D narrowed back to its own. A shape is width / height; 0 is the game's 4:3.
    extern float (*widescreenWanted)();            // the player's setting (set by the window build)
    extern bool (*widescreenHudCentred)();         // the HUD within a 16:9 area in the middle of a wider picture
    extern void (*widescreenShown)(float aspect);  // a published frame's shape to the window (set by the window build)
    float widescreenAspect();
    // Scr_view_cam_matrix builds the view (the game keeps it until the next): the shape it is widened to, kept for the
    // rest of what is made with it. viewWidth: how much more than 4:3 the view kept sees across (1 not widened).
    void noteCamera(float aspect);
    float viewWidth();

    // Widescreen, the 2D whose place its shape does not tell: what the game writes to its packet buffer between
    // beginPlace and endPlace (native sites in the functions that draw it, runtime/bofdq_port.cpp) keeps this place
    // in a wide frame (adaptHud). clearPlaces: the buffer at this address starts again (Ot_clear).
    enum class Place : uint8_t
    {
        None,
        Marker,   // put where a point of the 3D is on the screen (an enemy's HP, a damage number): about that point
        Centre,   // put by hand over the scene (the speech balloons): about the middle, like the scene
        Left,     // a line that starts at the left whatever its length (the menus' "Information")
        Party,    // the party's bars, one piece
        DCounter, // the D-Counter, one piece
        Map,      // the map of the areas: one drawing about the middle, its parts off a 4:3 screen shown
    };
    void beginPlace(const uint8_t *ram, Place place, int x = 0); // x: a marker's point, 0..511
    void endPlace(const uint8_t *ram);
    void clearPlaces(uint32_t buffer);
} // namespace bofdq::gs

namespace bofdq::scshot
{
    // The memory card's picture of the game (runtime/bofdq_scshot.cpp): Mc_scshot_buff_copy's draw of the frame into the
    // GS memory (natively a copy of the frame so far into the renderer's image kImage, where the GS stream draws it, read
    // back at the frame's end), Mc_scshot_send_to_memory's read of it to the save's buffer (an override: the store-image
    // from the texture store).
    constexpr uint8_t kImage = 2; // the renderer's auxiliary image the frame is copied into (1: the shadows')
    // Mc_scshot_buff_copy's native site: the picture's draw is coming (its place, from the game's RAM).
    void arm(uint8_t *ram);
    // A draw into a buffer the port does not draw (FRAME): true when it is the picture's (the GS reader copies the frame
    // so far into kImage there).
    bool drawn(uint64_t frame);
    // The frame's end (published): the copy read back into the GS memory and the save's buffer.
    void frameEnd(uint8_t *ram);
    void install(bozo::port::Registry &registry);
} // namespace bofdq::scshot

namespace bofdq::movie
{
    // The movie player's native parts (runtime/bofdq_movie.cpp): its display at the vblank, the decoder's pictures.
    void install(bozo::port::Registry &registry);
} // namespace bofdq::movie
