// Breath of Fire: Dragon Quarter's sound modules: Sony's modular synthesizer and Capcom's SNDDRV (ver227W), statically
// compiled from the player's disc (tools/bofdq_bozo_audio.py) and run by BozoEngine's native IRX host. The game reaches
// them through SIF RPC (CpCall_IOPSndDriver, servers 0x77777777/0x77777778) as it would the console's IOP; no IOP is
// modelled.
#include "bofdq_audio_modules.h"
#include "bofdq_port.h"
#include "bozo/libs/libraries.h"
#include "bozo/state.h"
#include <cctype>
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
                return;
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
