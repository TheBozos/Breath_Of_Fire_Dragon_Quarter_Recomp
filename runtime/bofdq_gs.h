// Breath of Fire: Dragon Quarter's drawing: the GS packets the game builds and sends (runtime/bofdq_gs.cpp) read into
// the native renderer's draws, and the textures it uploads (runtime/bofdq_tex.cpp).
#pragma once
#include "bozo/port.h"
#include "bozo/render/renderer.h"
#include "bozo/render/texture.h"
#include "bozo/state.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace bofdq::tex
{
    // The texture a GS TEX0 value names, decoded from the uploads (nullptr: its texels were never uploaded).
    std::shared_ptr<const bozo::render::Texture> fromTex0(uint64_t tex0);
    // A GIF IMAGE transfer to local memory (the registers BITBLTBUF, TRXPOS, TRXREG set before it), kept as an upload.
    void upload(uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg, const uint8_t *texels, size_t bytes);
    // A GIF local-to-local transfer (TRXDIR 2) between two kept images of the same format. False when it could not be made.
    bool copyLocal(uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg);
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
} // namespace bofdq::gs

namespace bofdq::movie
{
    // The movie player's native parts (runtime/bofdq_movie.cpp): its display at the vblank, the decoder's pictures.
    void install(bozo::port::Registry &registry);
} // namespace bofdq::movie
