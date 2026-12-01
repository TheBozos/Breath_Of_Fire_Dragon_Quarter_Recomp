// Breath of Fire: Dragon Quarter's sound modules: Sony's modular synthesizer and Capcom's SNDDRV (ver227W), statically
// compiled from the player's disc (tools/bofdq_bozo_audio.py) and run by BozoEngine's native IRX host. The game reaches
// them through SIF RPC (CpCall_IOPSndDriver, servers 0x77777777/0x77777778) as it would the console's IOP; no IOP is
// modelled.
#include "bofdq_audio_modules.h"
#include "bofdq_port.h"
#include "bozo/libs/libraries.h"
#include "bozo/state.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace bofdq
{
    namespace
    {
        std::unique_ptr<bozo::native::irx::CompiledLibraries> sound;
        // CpGetEEIOPStatus: the EE's copy of the driver's status words (gEEStat), at 0xd65380.
        constexpr uint32_t kEeIopStatus = 0xd65380;
    } // namespace

    void audioState(bozo::state::Archive &a) { sound->serialize(a); }
    std::string audioUnsaveable() { return sound ? sound->unsaveable() : std::string(); }

    void installAudio(bozo::libs::Libraries &libraries, uint8_t *eeRam)
    {
        sound = std::make_unique<bozo::native::irx::CompiledLibraries>(libraries, kBofdqAudioHeapStart);
        addBofdqAudioImages(*sound);
        // The IOP's clock moves with its timers and the EE, not with the drivers' work (BOFDQ_IOP_WORK_CLOCK=1: the
        // compiled code's instruction count instead).
        if (!std::getenv("BOFDQ_IOP_WORK_CLOCK"))
            sound->useWorkFreeClock();
        // SNDDRV.IRX streams the voices and music (IMAGE/STREAM/*.ADS) itself through cdvdman (sceCdRead, its stream):
        // the engine's native disc backend reads the disc image for it.
        sound->useNativeDiscFiles();
        libraries.audioProvider = [](uint64_t cycle) { return sound->advanceTo(cycle); };
        libraries.sif.transfer = [](uint32_t address, const uint8_t *bytes, uint32_t count)
        { sound->writeBuffer(address, bytes, count); };
        libraries.sif.allocateBuffer = [](uint32_t bytes) { return sound->allocateBuffer(bytes); };
        libraries.sif.freeBuffer = [](uint32_t address) { return sound->freeBuffer(address); };
        libraries.sif.resetProvider = [] { sound->reset(); };
        // The EE service SNDDRV binds (0x77777779): the game's _CpEEComRecieveThread 0x22f560 serves it with
        // _CpDivideEECom 0x22f5d0, answered here natively (the same results). By the command's top half:
        //   1: the reply is EE memory, read where the request's word 2 points;
        //   2, 3, 4: the request's word 2 is a driver status word, kept in gEEStat (+0x30, +0x20, +0x40); the reply 0;
        //   other: the reply 0.
        //
        // A sound clip streamed from EE memory (an ITEM / MAGIC archive's: an "SShd" header of 32 bytes, an "SSbd" one
        // of 16 at +0x20, then the data): after the stream's start (command 3), SNDDRV reads the headers, then the data
        // in 4 KB pieces. The game reuses that memory: the player models (OBJ/PLY0x.EMI) load over 0x1dad000, where the
        // items' and spells' clips go. In the station's dragon battle (T006) the dragon's model (PLY02.EMI) loads there
        // each time he acts, and the game may later start a clip from there with no archive loaded since: the headers
        // are the model's (SNDDRV then asks for a 3.5 GB piece). Not the disc's timing: the load ends 150 to 230 frames
        // before the clip starts, and timed, seeking reads lose the same clips (docs/RECOMP_NOTES.md, "A clip's header
        // gone"). A clip whose header is gone plays a moment of silence: a mono 44.1 kHz clip's headers (ITEM001.EMI's)
        // with one 4 KB piece of data, zeros.
        struct Stream
        {
            bool started = false, gone = false;
            uint32_t header = 0;
        };
        static Stream stream;
        static constexpr uint32_t kSilentShd[8] = {0x64685353u, 0x18u, 0x10u, 0xac44u, 1u, 0x20u, 0xffffffffu, 0xffffffffu};
        static constexpr uint32_t kSilentSbd[4] = {0x64625353u, 0x1000u, 0u, 0u};
        libraries.sif.eeServers[0x77777779u] = [eeRam](uint32_t command, std::span<const uint8_t> in, std::span<uint8_t> out)
        {
            uint32_t word2 = 0;
            if (in.size() >= 12)
                std::memcpy(&word2, in.data() + 8, 4);
            const uint32_t kind = command >> 16;
            if (kind == 1)
            {
                const uint32_t source = word2 & 0x1ffffffu;
                if (uint64_t(source) + out.size() > 0x2000000u)
                    throw std::runtime_error("SNDDRV's EE read is outside EE RAM");
                std::memcpy(out.data(), eeRam + source, out.size());
                if (stream.started && out.size() == 32) // (the clip's "SShd")
                {
                    stream.started = false;
                    stream.header = source;
                    stream.gone = std::memcmp(out.data(), "SShd", 4) != 0;
                    if (stream.gone)
                    {
                        std::fprintf(stderr, "[bofdq:audio] a clip's header at 0x%x is gone (%02x %02x %02x %02x): silence\n",
                                     source, out[0], out[1], out[2], out[3]);
                        std::memcpy(out.data(), kSilentShd, 32);
                    }
                }
                else if (stream.gone)
                {
                    if (out.size() == 16 && source == stream.header + 0x20u)
                        std::memcpy(out.data(), kSilentSbd, 16);
                    else if (source > stream.header)
                        std::memset(out.data(), 0, out.size());
                }
                if (std::getenv("BOFDQ_EECOM_TRACE")) // (SNDDRV's reads of EE memory: where, how much, the first words)
                {
                    uint32_t w[4] = {};
                    std::memcpy(w, eeRam + source, std::min<size_t>(16, out.size()));
                    std::fprintf(stderr, "[bofdq:eecom] %08x read %08x, %zu bytes: %08x %08x %08x %08x\n", command, word2,
                                 out.size(), w[0], w[1], w[2], w[3]);
                }
                return;
            }
            if (std::getenv("BOFDQ_EECOM_TRACE"))
                std::fprintf(stderr, "[bofdq:eecom] %08x word %08x\n", command, word2);
            if (kind == 3) // (a stream starts, or ends: the next 32-byte read is a clip's header)
            {
                stream.started = true;
                stream.gone = false;
            }
            static constexpr uint32_t offset[5] = {0, 0, 0x30, 0x20, 0x40};
            if (kind >= 2 && kind <= 4)
                std::memcpy(eeRam + kEeIopStatus + offset[kind], &word2, 4);
            std::memset(out.data(), 0, out.size());
        };
        // sceSifLoadModule's arguments go to the module as argv (Sound_init passes SNDDRV the string
        // CpMakeSnddrvInitStr builds).
        libraries.sif.moduleLoaderWithArguments = [](const std::string &path, const std::vector<std::string> &arguments)
        {
            auto name = path.substr(path.find_last_of("/\\") + 1);
            if (const auto version = name.find(';'); version != std::string::npos)
                name.resize(version);
            for (char &c : name)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            // The sound modules run compiled; everything else is answered at its EE API by BozoEngine's native libraries
            // (pad, memory card, CD) or not used (the HDD, USB mouse and network modules).
            static const char *const compiled[] = {"LIBSD.IRX", "SDRDRV.IRX", "MODMIDI.IRX", "MODHSYN.IRX", "MODMSIN.IRX",
                                                   "SNDDRV.IRX"};
            for (const char *c : compiled)
                if (name == c)
                    return sound->startImage(name + ";1", arguments);
            return 1;
        };
    }
} // namespace bofdq
