// Breath of Fire: Dragon Quarter on BozoEngine: the headless runner (bofdq-headless) and the window (bofdq).
// The headless runner prints what is not native yet: the end reason, unknown device accesses by site, library calls by
// name (BOFDQ_CALL_STATS=1). Each stop is the next thing to name or answer.
#include "bozo/app/frame_pacer.h"
#include "bozo/audio/wav.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/host/free_host.h"
#include "bozo/port.h"
#include "bofdq_functions.h"
#include "bofdq_text.h"
#include "bofdq_bot.h"
#include "bofdq_cheats.h"
#include "bofdq_gs.h"
#include "bofdq_menu.h"
#include "bofdq_port.h"
#include "bozo/render/renderer.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#ifdef BOFDQ_WITH_WINDOW
#include "bozo/app/app.h"
#include "bozo/app/audio_device.h"
#include "bozo/app/device_pad.h"
#include "bozo/app/window.h"
#include "bozo/app/video_settings.h"
#endif

void bofdqInstallCrashTrace(); // below: a crash's stack on stderr (both builds, on Windows)

namespace
{
    // BOFDQ_LOCKSTEP: the publishes the window has presented (WindowOptions::onPresented).
    std::atomic<uint64_t> g_presented{0};

    // The folder of this executable ("" when unknown).
    std::filesystem::path executableFolder()
    {
#ifdef _WIN32
        std::wstring buffer(32768, L'\0');
        const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (n == 0 || n >= buffer.size())
            return {};
        buffer.resize(n);
        return std::filesystem::path(buffer).parent_path();
#else
        std::error_code ec;
        const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
        return ec ? std::filesystem::path() : self.parent_path();
#endif
    }

    // A game folder staged by tools/bofdq_build.py (the release's launcher builds it on the player's machine) holds what
    // the build's absolute paths name in a developer's tree: the prepared ELF (bofdq.elf) and disc.iso beside the
    // executable. Each is taken from there when present, so the folder can be moved; --elf and --iso still come first.
    // Only a folder the stage step made (it writes bofdq_build.json): a developer's build folder is left as it is.
    void useStagedFolder(bozo::host::FreeOptions &options)
    {
        const std::filesystem::path here = executableFolder();
        std::error_code ec;
        if (here.empty() || !std::filesystem::exists(here / "bofdq_build.json", ec))
            return;
        if (std::filesystem::exists(here / "bofdq.elf", ec))
            options.elf = (here / "bofdq.elf").string();
        if (std::filesystem::exists(here / "disc.iso", ec))
            options.iso = (here / "disc.iso").string();
    }
} // namespace

int main(int argc, char **argv)
{
    bofdqInstallCrashTrace();
    bozo::host::FreeOptions options;
    options.framePeriodCycles = 294912000 / 60;
    bool window = false;
#ifdef BOFDQ_WITH_WINDOW
    window = true;
    bozo::app::setIdentity({"Breath of Fire: Dragon Quarter", "Breath_Of_Fire_Dragon_Quarter_Recomp", "bofdq-recomp", "SLUS_204.99"});
    bozo::app::WindowOptions windowOptions;
    windowOptions.title = "Breath of Fire: Dragon Quarter - BozoEngine";
    windowOptions.width = 960;
    windowOptions.height = 720;
#endif
    options.elf = BOFDQ_DEFAULT_ELF;
    options.iso = BOFDQ_DEFAULT_ISO;
    useStagedFolder(options); // (a release's game folder: bofdq.elf and disc.iso beside the executable)
    options.frames = window ? 0 : 600;
    options.printGameOutput = true;
    // CpEEInit_RpcClient busy-waits (CpEEWait, no syscall) for Capcom's sound driver to register its RPC servers before
    // the first frame: the IOP modules must advance while no frame ends.
    options.advanceLibrariesWhileStalled = true;
    std::string wav, dumpRam;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a == "--frames" && i + 1 < argc)
            options.frames = std::stoul(argv[++i]);
        else if (a == "--pad-script" && i + 1 < argc)
            options.padScript = argv[++i];
        else if (a == "--card-dir" && i + 1 < argc)
            options.cardDir = argv[++i];
        else if (a == "--elf" && i + 1 < argc)
            options.elf = argv[++i];
        else if (a == "--iso" && i + 1 < argc)
            options.iso = argv[++i];
        else if (a == "--wav" && i + 1 < argc)
            wav = argv[++i];
        else if (a == "--headless")
            window = false;
        else if (a == "--profile-io")
            options.profileIo = true;
        else if (a == "--quiet")
            options.printGameOutput = false;
        else if (a == "--mute")
            options.sound = false;
        else if (a == "--dump-ram" && i + 1 < argc)
            dumpRam = argv[++i];
        else if (a == "--load-state" && i + 1 < argc)
            options.loadState = argv[++i];
        else if (a == "--save-state" && i + 1 < argc)
            options.saveState = argv[++i];
        else if (a == "--save-state-at" && i + 1 < argc)
            options.saveStateFrame = std::stoul(argv[++i]);
#ifdef BOFDQ_WITH_WINDOW
        else if (a == "--no-vsync")
            windowOptions.vsync = false;
        else if (a == "--hidden") // no window on the desktop and no sound: captures from the offscreen picture
            windowOptions.hidden = true;
        else if (a == "--fullscreen")
            windowOptions.fullscreen = true;
        else if (a == "--capture-dir" && i + 1 < argc)
            windowOptions.captureDir = argv[++i];
        else if (a == "--capture-frame" && i + 1 < argc)
            windowOptions.captureFrames.push_back(std::stoull(argv[++i]));
#endif
        else
        {
            std::fprintf(stderr, "Usage: bofdq [--frames N] [--headless] [--elf FILE] [--iso FILE] [--card-dir DIR]\n"
                                 "             [--pad-script FILE] [--wav FILE] [--profile-io] [--quiet] [--mute]\n"
                                 "             [--dump-ram FILE] [--load-state FILE] [--save-state FILE --save-state-at N]\n"
                                 "             [--fullscreen] [--no-vsync] [--hidden] [--capture-dir DIR --capture-frame N]\n");
            return a == "--help" ? 0 : 2;
        }
    }
    // The disc image: the game reads everything past its executable through it (the CD library). Without it nothing
    // fails at once, but every disc read waits forever (a battle's first action never ends): stop here instead.
    if (std::error_code ec; options.iso.empty() || !std::filesystem::is_regular_file(options.iso, ec))
    {
        std::fprintf(stderr,
                     "bofdq: no disc image at \"%s\".\n"
                     "       Pass your Breath of Fire: Dragon Quarter (NTSC-U) image with --iso FILE, or build with\n"
                     "       -DBOFDQ_ISO=FILE (the default is the source tree's root, which a git worktree does not have).\n",
                     options.iso.c_str());
        return 2;
    }
    bool played = false; // a game a person plays: a window shown, no pad script, no story bot
#ifdef BOFDQ_WITH_WINDOW
    played = window && !windowOptions.hidden && options.padScript.empty() && !std::getenv("BOFDQ_BOT");
    // The memory cards of a played game live in the user folder (%APPDATA%\Breath_Of_Fire_Dragon_Quarter_Recomp: mc0,
    // mc1), so a save outlives the session without --card-dir. Headless and scripted runs (a pad script, the story bot,
    // a hidden window's captures) keep fresh cards in memory unless given --card-dir, so a test never touches the
    // player's saves; BOFDQ_MEMORY_CARDS=1 keeps them in memory for a played game too.
    if (played && options.cardDir.empty() && !std::getenv("BOFDQ_MEMORY_CARDS") && !bozo::app::userDirectory().empty())
    {
        options.cardDir = bozo::app::userDirectory().string();
        std::printf("[bofdq] memory cards in %s\n", options.cardDir.c_str());
    }
#endif
    // Translations (runtime/bofdq_text.cpp): the files in the game's folder (translations/), then the user folder's,
    // which replace their messages. The language is the one chosen in the game's Options (Video: Language), kept in
    // the user folder's language.ini, for a played game; other runs show the game's English (BOFDQ_LANGUAGE: any run).
    {
        std::vector<std::filesystem::path> folders{executableFolder() / "translations"};
        std::filesystem::path settings;
#ifdef BOFDQ_WITH_WINDOW
        if (!bozo::app::userDirectory().empty())
        {
            folders.push_back(bozo::app::userDirectory() / "translations");
            if (played)
                settings = bozo::app::userDirectory() / "language.ini";
        }
#endif
        bofdq::text::configure(folders, "", settings);
    }
    options.realTime = window;
    // Late frames (a slower PC, a Steam Deck) keep their sound: the console's clock, which the sound and the disc run on,
    // goes on by the time they took (docs/RECOMP_NOTES.md, "Late frames and the sound").
    options.hostTimeClock = window;
    options.gameTag = "SLUS-20499"; // a save state loads only into Dragon Quarter
    bozo::host::FreeHost host(options);
    bozo::ee::Dispatcher d(host);
    bofdq::installAudio(host.libraries(), d.runtime().memory.ram());
    // The console's clock (sceCdReadClock): the date a save shows on the LOAD screen (get_data_info, 0x261780) and
    // make_password (0x262150) are its only readers, nothing random. A played game gets the PC's local time, as a PS2's
    // clock is the real date; other runs keep the engine's fixed 2001/06/18 12:00, so they stay the same from run to
    // run. BOFDQ_CLOCK=host / fixed overrides.
    {
        const char *clock = std::getenv("BOFDQ_CLOCK");
        host.libraries().cd.hostClock = clock ? std::string(clock) == "host" : played;
    }
    // libmpeg for Sony's sample player (runtime/bofdq_movie.cpp): nothing written at Twisted Metal: Black's addresses,
    // the SDK's results; each picture held until its fields are due.
    host.libraries().mpegOptions.referenceLayout = false;
    host.libraries().mpegOptions.paced = true;
    host.libraries().mpegOptions.sdkNodata = false;
    // The game's sqrt (0x207c80) is libm's double one, software doubles: the argument in a0, the result in v0 (not
    // Twisted Metal: Black's float in f12 -> f0). Otherwise it hands back its argument: a distance squared (the lift's
    // walk off in X036 ran 2000 frames instead of 100, off the map).
    host.libraries().softDouble = true;
    // The disc's seeks (BozoEngine 0.7.26): a read 15,000 sectors or more from the last ends 55 ms later. The loader
    // (Cd_work, 0x75c580) polls sceCdSync(1) once a frame: a long seek's load comes 3 frames later, as on PCSX2, and
    // a battle action's data with it (docs/RECOMP_NOTES.md, "Frame timing").
    host.libraries().cd.seekTime = true;
    d.setFunctions(bofdq_function_table, bofdq_function_count, bofdq_resume_table, bofdq_resume_count);
    bozo::port::Registry registry;
    bofdq::install(d.runtime(), registry);
    bofdq::bot::installTraces(registry);
    bofdq::installState(*host.stateSections());
    std::string error;
    if (!host.setUp(d, bofdq_external_table, bofdq_external_count, &registry, error))
    {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    const size_t modules = bofdq::registerModules(d.runtime());
    std::printf("[bofdq] %zu overlay modules registered\n", modules);

    bozo::app::FramePacer pacer;
    pacer.setPaced(window);
    // BOFDQ_THREADS_AT=<frame>: every thread's state and pc at that frame (where a loop spins).
    const uint64_t threadsAt = std::getenv("BOFDQ_THREADS_AT") ? std::strtoull(std::getenv("BOFDQ_THREADS_AT"), nullptr, 0) : 0;
    // BOFDQ_LOCKSTEP=1 (a window): every game frame presented once, in order, the game held at each frame's end until the
    // window has shown it. The captures by frame (--capture-frame) then get each frame, none skipped: the flicker check
    // (tools/bofdq_flicker.py) compares frames that follow one another.
    static const bool lockstep = [] { const char *e = std::getenv("BOFDQ_LOCKSTEP"); return e && *e == '1'; }();
    host.onFrame = [&](uint64_t f, const R5900Context *ctx)
    {
        if (lockstep && window)
        {
            const uint64_t published = bozo::render::Renderer::instance().publishes();
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (g_presented.load(std::memory_order_acquire) < published && std::chrono::steady_clock::now() < limit)
                std::this_thread::yield();
        }
        if (threadsAt && f == threadsAt)
            for (const auto &[id, t] : d.kernel().threads())
                std::printf("[bofdq:threads] %d state=%u wait=%u object=%u entry=%x pc=%x %s\n", id, unsigned(t->state),
                            t->waitReason, t->waitObject, t->entry, t->frames.empty() ? 0 : t->frames.front()->ctx.pc,
                            host.functionAt(t->frames.empty() ? 0 : t->frames.front()->ctx.pc).c_str());
        // BOFDQ_WATCH=<addr>[,<addr>...]: a 32-bit word of the game's RAM each, logged when it changes (at frame ends).
        static const std::vector<uint32_t> watch = []
        {
            std::vector<uint32_t> out;
            if (const char *s = std::getenv("BOFDQ_WATCH"))
                for (char *end = nullptr; *s; s = *end ? end + 1 : end)
                    out.push_back(static_cast<uint32_t>(std::strtoul(s, &end, 16)) & 0x1fffffcu);
            return out;
        }();
        if (!watch.empty())
        {
            static std::vector<uint32_t> last(watch.size(), 0xdeadbeefu);
            const uint8_t *ram = d.runtime().memory.ram();
            for (size_t k = 0; k < watch.size(); ++k)
            {
                uint32_t v;
                std::memcpy(&v, ram + watch[k], 4);
                if (v != last[k])
                    std::printf("[bofdq:watch] frame %llu %06x = %08x\n", (unsigned long long)f, watch[k], v);
                last[k] = v;
            }
        }
        // BOFDQ_RAM_AT=<frame> (+ BOFDQ_RAM_FILE, default bofdq_ram.bin): the game's 32 MB of RAM written out at that frame.
        static const uint64_t ramAt = std::getenv("BOFDQ_RAM_AT") ? std::strtoull(std::getenv("BOFDQ_RAM_AT"), nullptr, 0) : 0;
        if (ramAt && f == ramAt)
        {
            const char *name = std::getenv("BOFDQ_RAM_FILE") ? std::getenv("BOFDQ_RAM_FILE") : "bofdq_ram.bin";
            if (FILE *out = std::fopen(name, "wb"))
            {
                std::fwrite(d.runtime().memory.ram(), 1, 32u << 20, out);
                std::fclose(out);
                std::printf("[bofdq] RAM at frame %llu written to %s\n", (unsigned long long)f, name);
            }
        }
        bofdq::bot::frame(d.runtime().memory.ram(), f, ctx ? ctx->pc : 0);
        bofdq::motion::frame();
        bofdq::cheats::apply(d.runtime().memory.ram()); // the frame boundary: the game thread
        bofdq::scshot::frameEnd(d.runtime().memory.ram()); // the memory card's picture, once its frame is published
        bofdq::menu::frame();
        if (bofdq::menu::takeQuitRequest()) // the Quit Game page's answer
            host.requestStop();
        pacer.frameEnd();
        if (f % 60 == 0)
            std::printf("[bofdq] frame=%llu pc=%x cycles=%llu\n", (unsigned long long)f, ctx->pc,
                        (unsigned long long)d.now());
    };
    bozo::audio::WavWriter recording;
    if (!wav.empty() && !recording.open(wav))
    {
        std::fprintf(stderr, "cannot open WAV %s\n", wav.c_str());
        return 2;
    }
#ifdef BOFDQ_WITH_WINDOW
    bofdq::cheats::registerMenu();
    bozo::app::DevicePad devices;
    bozo::app::AudioOptions audioOptions;
    bozo::app::AudioDevice audio(audioOptions);
    if (window && options.padScript.empty())
        host.libraries().pad.input = &devices;
#endif
    // BOFDQ_BOT=<script>: the story bot as player 1 (runtime/bofdq_bot.h).
    if (bofdq::bot::start(host))
        std::printf("[bofdq] the story bot plays player 1\n");
    host.onAudio = [&](uint64_t, const int16_t *pcm, size_t count)
    {
        if (recording.isOpen())
            recording.write(pcm, count);
#ifdef BOFDQ_WITH_WINDOW
        if (window && !windowOptions.hidden)
            audio.push(pcm, count);
#endif
    };
    auto run = [&]()
    {
#ifdef BOFDQ_WITH_WINDOW
        if (window && !windowOptions.hidden)
            audio.open();
#endif
        uint64_t frames = 0;
        // The run over, the drawing thread finishes the last frames' packets before this returns: the window tears its
        // GPU down once this thread ends, and a job still drawing then read freed buffers (0xC0000005 in openBatch at
        // exit, a run in about three under load), or held the atexit wait (the process hung at its end).
        try
        {
            frames = host.run();
        }
        catch (const std::exception &e)
        {
            bofdq::gs::sync();
            std::fprintf(stderr, "[bofdq] native failure: %s\n", e.what());
            return 1;
        }
        bofdq::gs::sync();
        if (!dumpRam.empty())
            if (FILE *f = std::fopen(dumpRam.c_str(), "wb"))
            {
                std::fwrite(d.runtime().memory.ram(), 1, 0x2000000u, f);
                std::fclose(f);
            }
        std::printf("[bofdq] frames=%llu end=%s\n", (unsigned long long)frames, host.endReason().c_str());
        std::fflush(stdout); // kept if something fails later on the way out (stdout is buffered into a file)
        const auto &stats = host.stats();
        std::printf("[bofdq] compatibility: %llu register accesses, %llu unknown; %llu native VU0 calls\n",
                    (unsigned long long)stats.ioAccesses, (unsigned long long)stats.ioUnknown,
                    (unsigned long long)stats.vu0Calls);
        std::printf("[bofdq] calls: %llu kernel, %llu library, %llu port overrides\n",
                    (unsigned long long)stats.kernelCalls, (unsigned long long)stats.libraryCalls,
                    (unsigned long long)stats.overrideCalls);
        for (const auto &[name, count] : stats.unanswered)
            std::printf("[bofdq:unanswered] %10llu %s\n", (unsigned long long)count, name.c_str());
        if (std::getenv("BOFDQ_CALL_STATS"))
        {
            std::vector<std::pair<uint64_t, std::string>> byName;
            for (const auto &[name, count] : stats.libraryByName)
                byName.emplace_back(count, name);
            std::sort(byName.rbegin(), byName.rend());
            for (const auto &[count, name] : byName)
                std::printf("[bofdq:lib] %10llu %s\n", (unsigned long long)count, name.c_str());
        }
        for (const auto &[site, counts] : stats.ioSites)
            std::printf("[bofdq:io] pc=%08x address=%08x reads=%llu writes=%llu %s\n", site.first, site.second,
                        (unsigned long long)counts[0], (unsigned long long)counts[1],
                        host.functionAt(site.first).c_str());
        return host.endReason().rfind("FAULT:", 0) == 0 ? 1 : 0;
    };
    int result;
#ifdef BOFDQ_WITH_WINDOW
    if (window)
    {
        if (windowOptions.hidden && !std::getenv("PS2X_VIDEO_CONFIG"))
        {
            const std::string none = (std::filesystem::temp_directory_path() / "bofdq_no_video.ini").string();
#ifdef _WIN32
            _putenv_s("PS2X_VIDEO_CONFIG", none.c_str());
#else
            setenv("PS2X_VIDEO_CONFIG", none.c_str(), 1);
#endif
        }
        bozo::app::video::loadAtStartup(windowOptions.width, windowOptions.height);
        // Widescreen in the Video tab: the 3D views widened to the shape chosen, the 2D kept in its own (bofdq_gs.h).
        bozo::app::video::offerWidescreen(true);
        bozo::app::video::offerWidescreenUltrawide(true);
        // The Video page in the game's Options (runtime/bofdq_menu.h): the Video tab's settings, from the game's thread.
        bofdq::menu::setAccess({[] { return bozo::app::video::shared(); },
                                [](const bozo::app::video::Settings &s, bool save) { bozo::app::video::post(s, save); }});
        bofdq::gs::widescreenWanted = []
        {
            const bozo::app::video::Shared shared = bozo::app::video::shared();
            const float aspect = bozo::app::video::widescreenAspect(shared.applied);
            // Monitors sold as 21:9 are 64:27 (2560 x 1080), 43:18 (3440 x 1440) or 12:5 (3840 x 1600): on one, its own
            // shape, so that no bar is left at the sides.
            if (shared.applied.widescreenUltrawide == 1 && aspect > 0.0f && shared.monitor.second > 0)
                if (const float own = static_cast<float>(shared.monitor.first) / static_cast<float>(shared.monitor.second);
                    own > 2.3f && own < 2.45f)
                    return own;
            return aspect;
        };
        bofdq::gs::widescreenHudCentred = [] { return bozo::app::video::shared().applied.widescreenHud16x9; };
        bofdq::gs::widescreenShown = [](float aspect) { bozo::app::setPictureAspect(aspect); };
        if (windowOptions.fullscreen)
            bozo::app::video::edited().mode = bozo::app::video::WindowMode::Borderless;
        windowOptions.videoSettings = true;
        if (lockstep)
        {
            windowOptions.lockstep = true;
            windowOptions.onPresented = [](uint64_t publishes) { g_presented.store(publishes, std::memory_order_release); };
        }
        bozo::app::Game game;
        game.run = run;
        game.stop = [&] { host.requestStop(); };
        game.framesEnded = [&] { return host.framesEnded(); };
        game.saveState = [&](int slot) { host.requestSave(bozo::app::stateSlotPath(slot)); };
        game.loadState = [&](int slot) {
            // An empty slot: a notice, and the game goes on (BozoEngine up to 0.7.54 ended the run on a missing file; 0.7.55
            // reports it, but only as "cannot open" with the path).
            const std::string path = bozo::app::stateSlotPath(slot);
            std::error_code ec;
            if (!std::filesystem::is_regular_file(path, ec))
            {
                std::fprintf(stderr, "[state] slot %d is empty (%s): nothing to load\n", slot, path.c_str());
                bozo::app::notify("Slot " + std::to_string(slot) + ": empty, nothing to load");
            }
            else
                host.requestLoad(path);
        };
        host.onStateMessage = [](bool, const std::string &message) { bozo::app::notify(message); };
        result = bozo::app::runWindow(windowOptions, game, &devices);
    }
    else
#endif
        result = run();
    recording.close();
    return result;
}

#if defined(_WIN32)
#include <atomic>

namespace
{
    // The faulting thread's stack, as exe+offset (addr2line -f -C -e bofdq.exe or bofdq-headless.exe <0x140000000 + offset>).
    LONG WINAPI crashTrace(EXCEPTION_POINTERS *pointers)
    {
        static std::atomic<bool> s_entered{false};
        if (s_entered.exchange(true))
            Sleep(INFINITE); // another thread's trace ends the process
        const EXCEPTION_RECORD &r = *pointers->ExceptionRecord;
        std::fprintf(stderr, "[bofdq] crash: exception 0x%08lx, thread %lu", static_cast<unsigned long>(r.ExceptionCode),
                     static_cast<unsigned long>(GetCurrentThreadId()));
        if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r.NumberParameters >= 2)
            std::fprintf(stderr, ", %s at 0x%llx", r.ExceptionInformation[0] == 0 ? "read" : r.ExceptionInformation[0] == 1 ? "write" : "execute",
                         static_cast<unsigned long long>(r.ExceptionInformation[1]));
        std::fprintf(stderr, "\n");
        CONTEXT context = *pointers->ContextRecord;
        for (int frame = 0; frame < 40 && context.Rip; ++frame)
        {
            HMODULE module = nullptr;
            char name[MAX_PATH] = "?";
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCSTR>(context.Rip), &module))
            {
                GetModuleFileNameA(module, name, MAX_PATH);
                const char *slash = std::strrchr(name, '\\');
                if (slash)
                    std::memmove(name, slash + 1, std::strlen(slash));
            }
            std::fprintf(stderr, "[bofdq] crash:   #%d %s+0x%llx\n", frame, name,
                         static_cast<unsigned long long>(context.Rip - reinterpret_cast<DWORD64>(module)));
            DWORD64 imageBase = 0;
            if (PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr))
            {
                void *handlerData = nullptr;
                DWORD64 establisher = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, function, &context, &handlerData, &establisher, nullptr);
            }
            else
            {
                context.Rip = *reinterpret_cast<DWORD64 *>(context.Rsp);
                context.Rsp += 8;
            }
        }
        std::fflush(stderr);
        TerminateProcess(GetCurrentProcess(), r.ExceptionCode);
        return EXCEPTION_EXECUTE_HANDLER;
    }
} // namespace

void bofdqInstallCrashTrace()
{
    SetUnhandledExceptionFilter(crashTrace);
    ULONG guarantee = 64 * 1024;
    SetThreadStackGuarantee(&guarantee);
}
#else
void bofdqInstallCrashTrace() {}
#endif
