// Breath of Fire: Dragon Quarter's native port boundary. No hardware execution or interpreter fallback.
//
// Native instruction sites: each `case 0x...u: // native site` below is listed for bozo-recomp by
// tools/bofdq_overrides_list.py (a "native 0xADDR" external): the instruction is replaced by this handler, inline.
#include "bofdq_port.h"
#include "bofdq_cheats.h"
#include "bofdq_gs.h"
#include "bozo/ee/dispatcher.h"

#include <cstring>

namespace bofdq
{
    namespace
    {
        void returnValue(R5900Context *ctx, int64_t v)
        {
            ctx->r[2].ud[0] = static_cast<uint64_t>(v);
            ctx->pc = ctx->r[31].uw[0];
        }
        void returnOne(uint8_t *, R5900Context *ctx, Runtime *) { returnValue(ctx, 1); }

        // sceCdTrayReq(mode, u_int *traycnt): Cd_init and Cd_disk_check ask whether the tray moved. It never does: the
        // count is 0, the command accepted (1).
        void cdTrayReq(uint8_t *ram, R5900Context *ctx, Runtime *)
        {
            const uint32_t count = ctx->r[5].uw[0] & 0x1ffffffu;
            if (count)
                std::memset(ram + count, 0, 4);
            returnValue(ctx, 1);
        }

        void returnZero(uint8_t *, R5900Context *ctx, Runtime *) { returnValue(ctx, 0); }

        bool nativeInstruction(uint8_t *ram, R5900Context *ctx, Runtime *rt, uint32_t pc)
        {
            switch (pc)
            {
            case 0x001532c0u: // native site: Effect_init+0x30, sd zero,0xd0(at): EXTWRITE off; there is no GS to write back
                return true;
            // Ot_draw sets VIF1's CHCR.TTE itself before each sceDmaSend (lbu, then sb in the FlushCache call's delay
            // slot): there is no channel; sceDmaSend's chain is read natively with its tags' VIF codes.
            case 0x00127378u: // native site: Ot_draw+0xb8, lbu a1,(a2): D1_CHCR's low byte
            case 0x001274b0u: // native site: Ot_draw+0x1f0, the same
                ctx->r[5].ud[0] = 0;
                return true;
            case 0x00127388u: // native site: Ot_draw+0xc8, sb v0,(a2): D1_CHCR, TTE set
            case 0x001274c0u: // native site: Ot_draw+0x200, the same
                return true;
            // movie_term: D_CTRL's RELE bit cleared (read, and, write): there is no DMA controller.
            case 0x0020b160u: // native site: movie_term+0x10, lw v1,-0x2000(at): D_CTRL
                ctx->r[3].ud[0] = 0;
                return true;
            case 0x0020b16cu: // native site: movie_term+0x1c, sw v0,-0x2000(at): D_CTRL
                return true;
            case 0x0020b180u: // native site: movie_term+0x30, lw v1,-0x6c78(gp): the decoder thread's id
            {
                // movie_term repeats TerminateThread / DeleteThread until DeleteThread returns the thread's id, as the PS2
                // kernel does; BozoEngine's returns 0 on success: 0 counts as the id (Onimusha's termAll, the same).
                uint32_t id;
                std::memcpy(&id, ram + 0x2c1f70 - 0x6c78, 4);
                ctx->r[3].ud[0] = ctx->r[2].sw[0] == 0 ? 0 : static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(id)));
                return true;
            }
            case 0x0015e88cu: // native site: Dragon_counter_addition+0x3c, addu v0,v0,s0: the D-Counter's rise (cheat)
                ctx->r[2].ud[0] = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(
                    ctx->r[2].uw[0] + static_cast<uint32_t>(bofdq::cheats::dCounterDelta(ctx->r[16].sw[0])))));
                return true;
            case 0x002667b4u: // native site: Mc_scshot_buff_copy+0x4, addiu v1,zero,0xff: the save's picture drawn (bofdq_scshot.cpp)
                ctx->r[3].ud[0] = 0xff;
                bofdq::scshot::arm(ram);
                return true;
            case 0x0020abe4u: // native site: vblankHandler+0x24 (the movie player's), ld v0,CSR: CSR.FIELD (bit 13)
                ctx->r[2].ud[0] = (bozo::port::vblankCount(rt) & 1u) << 13;
                return true;
            default:
                return false;
            }
        }
    } // namespace

    void install(Runtime &, bozo::port::Registry &r)
    {
        bofdq::cheats::install(r); // the warp's entry (Pl_map_check)
        // libcdvd calls BozoEngine does not answer (its CD library reads the ISO at once: no drive to stop).
        r.registerFunction(0x117248, cdTrayReq); // sceCdTrayReq
        r.registerFunction(0x116ec0, returnOne); // sceCdStop (cd_move_stop)
        r.registerFunction(0x116f70, returnOne); // sceCdPause (cd_move_pause)
        // sceVpu0Reset (dma_init): resets VIF0 and VU0 through their registers. VU0's programs are native: nothing to reset.
        r.registerFunction(0x103ea0, returnZero);
        bofdq::gs::install(r); // the frame's packets read natively, the textures, the frame boundary
        bofdq::scshot::install(r); // the memory card's picture (Mc_scshot_send_to_memory)
        r.nativeGraphics(&nativeInstruction);
    }
} // namespace bofdq
