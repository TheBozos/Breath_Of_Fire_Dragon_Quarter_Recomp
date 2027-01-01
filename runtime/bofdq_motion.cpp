// Breath of Fire: Dragon Quarter's motion changes, kept smooth when one interrupts another (issue 13). Every address
// is the game's own, named by the ELF's symbols.
//
// An object's motion (its sequence: standing, walking, running, ...) is changed by Obj_seq_set (0x187770, a0 the
// object, a1 the sequence). It copies the motion playing to the object's "old" frame (Obj_frame_now_to_old: its
// keyframe state, the frame buffer at 0x551560 + 0x4980 * slot, +0x1000 into +0x10c0, the old sequence and frame at
// +0xaa and +0xae), sets the new one (+0xa8, +0xac), and starts a cross-fade: a count of 15 at +0xa6 and the flag 0x10
// in +0xa3. Each frame obj_motion_matrix (0x189460, a0 the object) poses the new motion's bones into the scratchpad
// (0x70000180: 0x24 bytes a bone, rotation, translation, scale; 64 at most) and, while the flag is set, the old one's
// into 0x70000a80, then Obj_blend_matrix (0x188ef0, a0 the model, a1 the count; its only caller) mixes them, the old
// one weighted by the table at 0x29d080 (0.983 at 15 down to 0.017 at 1), and the count goes down; Obj_matrix makes the
// bones' matrices from 0x70000180.
//
// The old pose is the previous motion as it was keyed, not as it was shown. A change while a fade is under way (a
// stick tapped: standing, walking for 3 frames, standing again) fades from the walk's own pose, a full stride, which
// was barely on screen: the body jumped to mid-stride and back within a frame or two (PCSX2 shows the same). Here a
// change that interrupts a fade starts from the pose that was on screen instead: the blended bones are kept after each
// Obj_blend_matrix, and for the new fade they replace the old motion's pose in 0x70000a80, held still while it fades
// out. A change that interrupts nothing is the game's own. Only the drawn bones change: positions, speeds and timing
// are the game's. BOFDQ_RAW_MOTION=1 turns it off (the original's poses, for comparisons with PCSX2).
#include "bofdq_port.h"

#include "bofdq_functions.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace bofdq::motion
{
    namespace
    {
        constexpr uint32_t kShown = 0x180, kOld = 0xa80, kPoseBytes = 0x900; // scratchpad offsets, 64 bones
        constexpr uint32_t kRamMask = 0x1ffffff;
        constexpr uint64_t kFreshFrames = 8; // a pose older than this is not the one on screen

        struct Pose
        {
            uint32_t model = 0;  // the object's model (+0xb0) when it was kept
            uint64_t when = 0;   // the game frame it was kept at
            bool held = false;   // the fade under way starts from `from`
            std::array<uint8_t, kPoseBytes> shown{}, from{};
        };

        // The game thread's only.
        std::unordered_map<uint32_t, Pose> g_poses;
        uint32_t g_object = 0; // the object obj_motion_matrix is posing
        uint64_t g_lastVblank = 0;
        uint64_t g_frame = 0; // (frames, not vblanks: a late frame is several of these on the host's clock)

        bool enabled()
        {
            static const bool on = [] {
                const char *e = std::getenv("BOFDQ_RAW_MOTION");
                return !(e && *e == '1');
            }();
            return on;
        }

        uint32_t u32(const uint8_t *ram, uint32_t at)
        {
            uint32_t v;
            std::memcpy(&v, ram + (at & kRamMask), 4);
            return v;
        }

        // obj_motion_matrix (0x189460): the object posed, for Obj_blend_matrix.
        void objMotionMatrix(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            if (!enabled())
            {
                obj_motion_matrix_0x189460(ram, ctx, rt);
                return;
            }
            const uint64_t now = bozo::port::vblankCount(rt);
            if (now < g_lastVblank || g_poses.size() > 4096)
                g_poses.clear(); // a state loaded (the clock went back), or more objects than the game has
            g_lastVblank = now;
            const uint32_t before = g_object;
            g_object = ctx->r[4].uw[0] & kRamMask;
            obj_motion_matrix_0x189460(ram, ctx, rt);
            g_object = before;
        }

        // Obj_blend_matrix (0x188ef0, a0 the model, a1 the count): the old pose replaced by the one held, then the
        // blend's result kept as the pose shown.
        void objBlendMatrix(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            if (!enabled() || g_object == 0)
            {
                Obj_blend_matrix_0x188ef0(ram, ctx, rt);
                return;
            }
            uint8_t *spr = bozo::port::scratchpad(rt);
            const uint32_t model = ctx->r[4].uw[0];
            Pose &pose = g_poses[g_object];
            if (pose.held && pose.model == model)
                std::memcpy(spr + kOld, pose.from.data(), kPoseBytes);
            Obj_blend_matrix_0x188ef0(ram, ctx, rt);
            std::memcpy(pose.shown.data(), spr + kShown, kPoseBytes);
            pose.model = model;
            pose.when = g_frame;
        }

        // Obj_seq_set (0x187770, a0 the object, a1 the sequence): a change during a fade fades from the pose shown.
        void objSeqSet(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            if (!enabled())
            {
                Obj_seq_set_0x187770(ram, ctx, rt);
                return;
            }
            const uint32_t object = ctx->r[4].uw[0] & kRamMask;
            uint16_t count;
            std::memcpy(&count, ram + object + 0xa6, 2);
            const bool fading = (ram[object + 0xa3] & 0x10) != 0 && count != 0;
            Obj_seq_set_0x187770(ram, ctx, rt);
            const auto it = g_poses.find(object);
            if (it == g_poses.end())
                return;
            Pose &pose = it->second;
            pose.held = fading && pose.model == u32(ram, object + 0xb0) &&
                        g_frame - pose.when <= kFreshFrames;
            if (pose.held)
                pose.from = pose.shown;
        }
    } // namespace

    void frame() { ++g_frame; }

    void install(bozo::port::Registry &registry)
    {
        registry.registerFunction(0x189460, objMotionMatrix); // obj_motion_matrix
        registry.registerFunction(0x188ef0, objBlendMatrix);  // Obj_blend_matrix
        registry.registerFunction(0x187770, objSeqSet);       // Obj_seq_set
    }
} // namespace bofdq::motion
