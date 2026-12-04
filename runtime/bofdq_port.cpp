// Breath of Fire: Dragon Quarter's native port boundary. No hardware execution or interpreter fallback.
//
// Native instruction sites: each `case 0x...u: // native site` below is listed for bozo-recomp by
// tools/bofdq_overrides_list.py (a "native 0xADDR" external): the instruction is replaced by this handler, inline.
#include "bofdq_port.h"
#include "bofdq_cheats.h"
#include "bofdq_gs.h"
#include "bofdq_functions.h"
#include "bozo/ee/dispatcher.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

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

        // ExitDeleteThread() (movie_thread's end, 0x20b57c, every movie; and 0x115a8c's thread): BozoEngine's kernel
        // erases the calling thread at once, its frames with it, while Dispatcher::runFrame still writes to the frame it
        // ran (f.status, f.ran, as the guest stops): a write to freed memory, a crash once the heap had given that page
        // back (1 boot in about 70, as START skipped the boot movie). The thread ends as ExitThread ends it (dormant, its
        // frames kept) and is deleted at the frame's end (deleteExitedThreads), when no dispatch holds it. The kernel
        // never reuses a thread id: the ids given out after it are the same.
        // Fixed in BozoEngine itself (TheBozos/BozoEngine#231: the kernel keeps what a call took away until
        // the next dispatch, Kernel::releaseRetired): built on such an engine, the port needs none of this.
        template <typename K>
        constexpr bool kEngineRetiresThreads = requires(K &k) { k.releaseRetired(); };
        std::vector<int32_t> g_exited;

        void exitDeleteThread(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            g_exited.push_back(bozo::port::kernel(rt).running());
            ExitThread_0x10c250(ram, ctx, rt); // the ExitThread syscall: the guest stops there
        }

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
            // BOFDQ_EECOM_TRACE=1 (with runtime/bofdq_audio.cpp's SNDDRV reads): the clips started from EE memory and the
            // files asked for, with their callers.
            case 0x0012d0f0u: // native site: Ads_play_on_memory+0x10, move s2,a0: the clip's EE address
                ctx->r[18].ud[0] = ctx->r[4].ud[0];
                if (std::getenv("BOFDQ_EECOM_TRACE"))
                {
                    // The battle's acting record (gp - 0x6e1c): +1 its kind, +0x1b0 the action, +0x1b2 its type.
                    uint32_t record = 0;
                    std::memcpy(&record, ram + ((ctx->r[28].uw[0] - 0x6e1c) & 0x1ffffffu), 4);
                    uint16_t action = 0;
                    uint8_t kind = 0, type = 0;
                    if (record)
                    {
                        record &= 0x1ffffffu;
                        kind = ram[record + 1];
                        std::memcpy(&action, ram + record + 0x1b0, 2);
                        type = ram[record + 0x1b2];
                    }
                    std::fprintf(stderr, "[bofdq:clip] vblank %llu Ads_play_on_memory(0x%x) from 0x%x; action %x type %x kind %x\n",
                                 (unsigned long long)bozo::port::vblankCount(rt), ctx->r[4].uw[0], ctx->r[31].uw[0], action,
                                 type, kind);
                }
                return true;
            case 0x0011fc74u: // native site: Cd_read_emi+0x4, addiu a3,zero,1: the file asked for
                ctx->r[7].ud[0] = 1;
                if (std::getenv("BOFDQ_EECOM_TRACE"))
                    std::fprintf(stderr, "[bofdq:clip] vblank %llu Cd_read_emi(0x%x) from 0x%x\n",
                                 (unsigned long long)bozo::port::vblankCount(rt), ctx->r[4].uw[0] & 0xffffu,
                                 ctx->r[31].uw[0]);
                return true;
            // A player model's load (OBJ/PLY0x.EMI) stages its compressed data over the spells' memory (0x1dad000, where
            // a spell's archive puts its clip), but Battle_magic_load keeps the last spell archive it read (battle work
            // + 0xdc, 0x550fbc) until the next unit's turn (btl_phase_000) and skips reading it again. The dragon dive
            // reads its archive (MAGIC135), plays its clip from 0x1dad000, then loads the dragon's model (PLY02): a
            // second dive in the same turn (AP left: the infinite AP cheat, or a state saved under it) played the
            // model's bytes. The model's load forgets the spell archive, so the next spell reads its archive again.
            case 0x00163298u: // native site: Pl_file_load_req+0x18, move s0,a0: the model's index
                ctx->r[16].ud[0] = ctx->r[4].ud[0];
                ram[0x550fbc] = 0xff; // (no spell archive: 0xffff)
                ram[0x550fbd] = 0xff;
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
        if constexpr (!kEngineRetiresThreads<bozo::ee::Kernel>)
            r.registerFunction(0x10c260, exitDeleteThread); // ExitDeleteThread: the thread deleted at the frame's end
        bofdq::gs::install(r); // the frame's packets read natively, the textures, the frame boundary
        bofdq::scshot::install(r); // the memory card's picture (Mc_scshot_send_to_memory)
        r.nativeGraphics(&nativeInstruction);
    }

    void deleteExitedThreads(bozo::ee::Kernel &kernel)
    {
        for (const int32_t id : g_exited)
            if (const bozo::ee::Thread *t = kernel.thread(id);
                t && t->state == bozo::ee::ThreadState::Dormant && kernel.running() != id)
                kernel.deleteThread(id, false);
        g_exited.clear();
    }
} // namespace bofdq
