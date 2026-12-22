// Breath of Fire: Dragon Quarter's native port boundary. No hardware execution or interpreter fallback.
//
// Native instruction sites: each `case 0x...u: // native site` below is listed for bozo-recomp by
// tools/bofdq_overrides_list.py (a "native 0xADDR" external): the instruction is replaced by this handler, inline.
#include "bofdq_port.h"
#include "bofdq_cheats.h"
#include "bofdq_gs.h"
#include "bofdq_menu.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/recomp.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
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

        // The frame's clock from Timer 0's restart (main zeroes T0_COUNT before swap_dbl_buff each frame): the engine's
        // cycles and checkpoints there.
        uint64_t s_frameCycles = 0, s_frameCheckpoints = 0;

        // BOFDQ_FRAME_PROBE=1: point 0 Timer 0's restart, 1 after Ot_draw and Pad_read, 2 a Route_check, 3 a route
        // timer read: the cycles and checkpoints since the restart, and the lines (Timer 0's count, 18743 cycles each).
        void probeFrame(const R5900Context *ctx, int point, uint32_t value = 0)
        {
            static const bool on = std::getenv("BOFDQ_FRAME_PROBE") != nullptr;
            if (point == 0)
            {
                s_frameCycles = ctx->cycles;
                s_frameCheckpoints = ctx->checkpoints;
            }
            if (!on)
                return;
            const uint64_t since = ctx->cycles - s_frameCycles;
            std::fprintf(stderr, "[bofdq:probe] %d +%llu cycles, +%llu checkpoints, %llu lines, read %u\n", point,
                         (unsigned long long)since, (unsigned long long)(ctx->checkpoints - s_frameCheckpoints),
                         (unsigned long long)(since / 18743u), value);
        }

        // The route search's reads of Timer 0 (the 13 in route_ck000..route_ck040): the count it compares with 193 to
        // stop for the frame (docs/RECOMP_NOTES.md "Frame timing"). The engine's timer runs about 3.5 times too fast
        // there (its cost model, and each read of an unchanged count charged a scanline as a polling loop's), so the
        // search did a third of PCSX2's work a frame and an enemy's turn start lasted 100-180 frames instead of 67-104.
        // The count is instead K * the checkpoints since Timer 0's restart / 1000 (+ B): K = 2.5 gives PCSX2's turn
        // starts to the frame. BOFDQ_ROUTE_K and BOFDQ_ROUTE_B change it, BOFDQ_ROUTE_TIMER=engine reads the engine's.
        uint32_t routeTimer(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            static const char *mode = std::getenv("BOFDQ_ROUTE_TIMER");
            static const double b = std::getenv("BOFDQ_ROUTE_B") ? std::atof(std::getenv("BOFDQ_ROUTE_B")) : 0.0;
            static const double k = std::getenv("BOFDQ_ROUTE_K") ? std::atof(std::getenv("BOFDQ_ROUTE_K")) : 2.5;
            uint32_t v;
            if (mode && std::strcmp(mode, "engine") == 0)
                v = bozo::load<uint32_t>(ram, ctx, rt, 0x10000000u) & 0xffffu;
            else // (held at 0xffff: a count wrapped back under 193 would never stop the search)
                v = static_cast<uint32_t>(std::min(65535.0, std::max(0.0, b + k * static_cast<double>(ctx->checkpoints - s_frameCheckpoints) / 1000.0)));
            probeFrame(ctx, 3, v);
            return v;
        }

        // A float's bits times k (both positive here: the register's upper half stays zero).
        int32_t loadWord(const uint8_t *ram, uint32_t address)
        {
            int32_t v;
            std::memcpy(&v, ram + (address & 0x1ffffffu), 4);
            return v;
        }
        // ld ra,offset(sp) at the end of a function whose 2D has a place (bofdq_gs.h).
        bool placeEnd(const uint8_t *ram, R5900Context *ctx, uint32_t offset)
        {
            std::memcpy(&ctx->r[31].ud[0], ram + ((ctx->r[29].uw[0] + offset) & 0x1ffffffu), 8);
            bofdq::gs::endPlace(ram);
            return true;
        }
        uint64_t scaledFloat(uint32_t bits, float k)
        {
            float f;
            std::memcpy(&f, &bits, 4);
            f *= k;
            std::memcpy(&bits, &f, 4);
            return bits;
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
            // Widescreen (bofdq_gs.h): Scr_view_cam_matrix's two constants, as PCSX2's widescreen patch changes them.
            case 0x0012dd20u: // native site: Scr_view_cam_matrix+0x1b0, ori v0,v0,0xf700: the screen matrix's x scale (179.97)
            {
                bofdq::gs::noteCamera(bofdq::gs::widescreenAspect());
                const float wide = bofdq::gs::viewWidth(); // (16:9: the same view 4/3 wider)
                ctx->r[2].ud[0] = wide != 1.0f ? scaledFloat(0x4333f700u, 1.0f / wide) : 0x4333f700u;
                return true;
            }
            case 0x0012de70u: // native site: Scr_view_cam_matrix+0x300, ori v1,v1,0x147b: the clip's horizontal extent (2.845)
            {
                const float wide = bofdq::gs::viewWidth();
                ctx->r[3].ud[0] = wide != 1.0f ? scaledFloat(0x4036147bu, wide) : 0x4036147bu;
                return true;
            }
            case 0x001b9c3cu: // native site: Particle_trans+0x85c, ori v0,v0,0xf700: its own copy of the x scale (the view's)
            {
                const float wide = bofdq::gs::viewWidth();
                ctx->r[2].ud[0] = wide != 1.0f ? scaledFloat(0x4333f700u, 1.0f / wide) : 0x4333f700u;
                return true;
            }
            // Widescreen: the 2D whose place adaptHud (bofdq_gs.cpp) is told: where the functions that draw it start and end.
            case 0x002696f4u: // native site: Zen_map_disp+0x94, move s2,v0: the map of the areas, after its backdrop
                ctx->r[18].ud[0] = ctx->r[2].ud[0];
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Map);
                return true;
            case 0x002698a8u: // native site: Zen_map_disp+0x248, addiu a0,zero,0x10: its end
                ctx->r[4].ud[0] = 0x10;
                bofdq::gs::endPlace(ram);
                return true;
            case 0x0012712cu: // native site: Ot_clear+0x4c, sw a0,-0x6d88(gp): the packet buffer starts again
                std::memcpy(ram + 0x2c1f70 - 0x6d88, &ctx->r[4].uw[0], 4);
                bofdq::gs::clearPlaces(ctx->r[4].uw[0]);
                return true;
            case 0x001d927cu: // native site: Em_hp_win_disp+0xac, lbu v1,3(s5): an enemy's name and HP, at the point in +0x14
                ctx->r[3].ud[0] = ram[(ctx->r[21].uw[0] + 3) & 0x1ffffffu];
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Marker, loadWord(ram, ctx->r[21].uw[0] + 0x14));
                return true;
            case 0x00144114u: // native site: sprite_disp+0x84, lw v0,0x38(sp): a mark over a character's head, at pos2disp's x
                ctx->r[2].ud[0] = static_cast<uint64_t>(static_cast<int64_t>(loadWord(ram, ctx->r[29].uw[0] + 0x38)));
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Marker, static_cast<int16_t>(loadWord(ram, ctx->r[29].uw[0] + 0x3c)));
                return true;
            case 0x00149be0u: // native site: pl_rin_target_disp+0x230, lhu a2,-0x6d58(gp): Lin's target
                ctx->r[6].ud[0] = static_cast<uint16_t>(loadWord(ram, 0x2c1f70 - 0x6d58));
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Marker, ctx->r[16].sw[0]);
                return true;
            case 0x001e6abcu: // native site: mono05_disp+0xdc, move a1,s1: a mark over a thing (24 wide, s1 its left)
                ctx->r[5].ud[0] = ctx->r[17].ud[0];
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Marker, ctx->r[17].sw[0] + 12);
                return true;
            case 0x001e6eccu: // native site: Mono06+0x19c, lbu v0,4(s0): the same
                ctx->r[2].ud[0] = ram[(ctx->r[16].uw[0] + 4) & 0x1ffffffu];
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Marker, ctx->r[17].sw[0] + 12);
                return true;
            case 0x001f6590u: // native site: Bkaiwa_disp2+0x10, move s4,a0: a damage number
                ctx->r[20].ud[0] = ctx->r[4].ud[0];
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Marker, ctx->r[4].sw[0]);
                return true;
            case 0x0014179cu: // native site: kaiwa_win_disp+0xc, addiu a1,a1,-0x2ad0: a speech balloon
                ctx->r[5].ud[0] = 0x7cd530u;
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Centre);
                return true;
            case 0x0014245cu: // native site: kaiwa_win_disp2+0xc, addiu a1,a1,-0x2ad0: a speech balloon
                ctx->r[5].ud[0] = 0x7cd530u;
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Centre);
                return true;
            case 0x001436ecu: // native site: select_win_disp+0xc, addiu a1,a1,-0x2ad0: a speech balloon (its choices)
                ctx->r[5].ud[0] = 0x7cd530u;
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Centre);
                return true;
            case 0x001bf974u: // native site: win04_info_trans+0x4, lui at,0x76: the menus' Information line
                ctx->r[1].ud[0] = 0x760000u;
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Left);
                return true;
            case 0x001b7324u: // native site: win02_cfinfo_trans+0x4, lui at,0x76: the title's options' the same
                ctx->r[1].ud[0] = 0x760000u;
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Left);
                return true;
            case 0x0021f06cu: // native site: win07_info_trans+0xc, move s1,a0: the save screen's the same
                ctx->r[17].ud[0] = ctx->r[4].ud[0];
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Left);
                return true;
            case 0x00175398u: // native site: field_plate_disp+0x18, move s3,a0: the party's bars
                ctx->r[19].ud[0] = ctx->r[4].ud[0];
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Party);
                return true;
            case 0x001754f0u: // native site: battle_plate_disp+0x10, move s5,a0: the party's bars
                ctx->r[21].ud[0] = ctx->r[4].ud[0];
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Party);
                return true;
            case 0x001bff2cu: // native site: win04_plate_trans+0x2c, lh a1,0x14(s2): the party's bars
                ctx->r[5].ud[0] = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int16_t>(loadWord(ram, ctx->r[18].uw[0] + 0x14))));
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::Party);
                return true;
            case 0x00172eccu: // native site: Dcounter_disp+0x1c, move s3,a0: the D-Counter
                ctx->r[19].ud[0] = ctx->r[4].ud[0];
                bofdq::gs::beginPlace(ram, bofdq::gs::Place::DCounter);
                return true;
            case 0x001441b0u: // native site: the end of sprite_disp, ld ra,0x10(sp)
            case 0x001417d4u: // native site: the end of kaiwa_win_disp, ld ra,0x10(sp)
            case 0x00142494u: // native site: the end of kaiwa_win_disp2, ld ra,0x10(sp)
            case 0x0014377cu: // native site: the end of select_win_disp, ld ra,0x10(sp)
            case 0x001bfd44u: // native site: the end of win04_info_trans, ld ra,0x10(sp)
            case 0x001b75bcu: // native site: the end of win02_cfinfo_trans, ld ra,0x10(sp)
                return placeEnd(ram, ctx, 0x10);
            case 0x0021f434u: // native site: the end of win07_info_trans, ld ra,0x20(sp)
                return placeEnd(ram, ctx, 0x20);
            case 0x001c0190u: // native site: the end of win04_plate_trans, ld ra,0x30(sp)
                return placeEnd(ram, ctx, 0x30);
            case 0x001e6ae4u: // native site: the end of mono05_disp, ld ra,0x40(sp)
            case 0x001754bcu: // native site: the end of field_plate_disp, ld ra,0x40(sp)
                return placeEnd(ram, ctx, 0x40);
            case 0x001e6f28u: // native site: the end of Mono06, ld ra,0x50(sp)
            case 0x001f6614u: // native site: the end of Bkaiwa_disp2, ld ra,0x50(sp)
            case 0x00173344u: // native site: the end of Dcounter_disp, ld ra,0x50(sp)
                return placeEnd(ram, ctx, 0x50);
            case 0x001755a0u: // native site: the end of battle_plate_disp, ld ra,0x60(sp)
                return placeEnd(ram, ctx, 0x60);
            case 0x001d97b4u: // native site: the end of Em_hp_win_disp, ld ra,0x70(sp)
            case 0x00149c48u: // native site: the end of pl_rin_target_disp, ld ra,0x70(sp)
                return placeEnd(ram, ctx, 0x70);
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
            // BOFDQ_FRAME_PROBE=1: the EE clock (the engine's cycles) at three points of main's frame, from Timer 0's
            // restart (main zeroes T0_COUNT before swap_dbl_buff; the route search reads it to share its work over
            // frames, docs/RECOMP_NOTES.md "Frame timing"): after the restart, after Ot_draw and Pad_read, at each
            // Route_check.
            case 0x00124854u: // native site: main+0x34, lui at,0x97: just after Timer 0's restart
                ctx->r[1].ud[0] = 0x970000u;
                probeFrame(ctx, 0);
                return true;
            case 0x00124890u: // native site: main+0x70, lui v0,0x8f: after Ot_draw and Pad_read
                ctx->r[2].ud[0] = 0x8f0000u;
                probeFrame(ctx, 1);
                return true;
            case 0x001dcf80u: // native site: Route_check+0, addiu sp,sp,-16: a step of the enemies' route search
                ctx->r[29].ud[0] = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(ctx->r[29].uw[0] - 16u)));
                probeFrame(ctx, 2);
                return true;
            case 0x001dd764u: // native site: the route search, lw v1,0(at): Timer 0's count (routeTimer)
            case 0x001dd92cu: // native site: the route search, lw v1,0(at): Timer 0's count (routeTimer)
            case 0x001ddb4cu: // native site: the route search, lw v1,0(at): Timer 0's count (routeTimer)
            case 0x001ddd88u: // native site: the route search, lw v1,0(at): Timer 0's count (routeTimer)
            case 0x001ddee4u: // native site: the route search, lw v1,0(at): Timer 0's count (routeTimer)
            case 0x001de0acu: // native site: the route search, lw v1,0(at): Timer 0's count (routeTimer)
            case 0x001de2d4u: // native site: the route search, lw v1,0(at): Timer 0's count (routeTimer)
            case 0x001de524u: // native site: the route search, lw v1,0(at): Timer 0's count (routeTimer)
            case 0x001de6e4u: // native site: the route search, lw v1,0(at): Timer 0's count (routeTimer)
            case 0x001de8acu: // native site: the route search, lw v1,0(at): Timer 0's count (routeTimer)
            case 0x001dead4u: // native site: the route search, lw v1,0(at): Timer 0's count (routeTimer)
            case 0x001def58u: // native site: the route search, lw v1,0(at): Timer 0's count (routeTimer)
            case 0x001df19cu: // native site: the route search, lw v1,0(at): Timer 0's count (routeTimer)
                ctx->r[3].ud[0] = routeTimer(ram, ctx, rt);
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
        bofdq::menu::install(r); // the port's pages in the game's Options (Video, Cheats, Quit Game)
        bofdq::motion::install(r); // motion changes kept smooth when one interrupts another's fade
        r.nativeGraphics(&nativeInstruction);
    }
} // namespace bofdq
