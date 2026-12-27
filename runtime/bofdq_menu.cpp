// The port's pages inside the game's Options screen (bofdq_menu.h). Every address is the game's own, named by the ELF's
// symbols.
//
// - The screen: the config task (0x75d3f0: +8 the row, +0x14 the Information line's message id) is run by Sub_config,
//   from the title's Config and from the camp menu's cmmd_config; its input is config_prm_select (0x26b8f0: up / down
//   on the repeating pad word 0x7fda20, the decide and cancel masks at 0x7fd880 / 0x7fd882 on the pressed word
//   0x7fd9d0, nothing while a fade runs, 0x7fd80e; at its end the row's message id from the table at 0x2b5af0). Its
//   drawing is win02_config_trans0 (0x1b5900, the title's) or win04_config_trans0 (0x1c7350, the camp's, the same
//   code), called twice a frame through the window's table: the window's +0xe says which half, 0 the panels and the
//   text (Window_disp, Window_title_sheet, Winprint_str into the window's text buffer), 1 the cursors (Light_csr_disp,
//   the row's highlight; Waku_csr_disp, the frames on the values chosen). Its geometry is the window's +0x14 x, +0x16
//   y, +0x18 width (both screens: 0x5a, 7, 0x14c). The Information line (win02_cfinfo_trans / win04_info_trans)
//   prints Mess_adrs_get(the task's +0x14).
// - The pages: overrides of config_prm_select (L1 / R1 turn the page; on Options the game's own input runs) and of the
//   two drawings (on Options the game's own, with the L1 / R1 icons by the title; else the page drawn by the same
//   calls, same sizes, same font). Mess_adrs_get answers the pages' help ids (0xef00 + n) with the port's text,
//   written to RAM nothing uses (0xf0000-0xfbfff, between the kernel's and the ELF's); the pages' own text goes there
//   too, each drawing's copied into the window's buffer by Winprint_str.
// - Guest calls from an override run with ra the override's own return address: if the game's code leaves in the
//   middle (an event due: kernel.md section 3b), the call goes on from the dispatcher and returns where the override
//   would have, the rest of that drawing skipped.
#include "bofdq_menu.h"

#include "bofdq_cheats.h"
#include "bofdq_functions.h"
#include "bofdq_text.h"

#include "bozo/render/renderer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

namespace bofdq::menu
{
    namespace
    {
        namespace video = bozo::app::video;
        using GuestFn = void (*)(uint8_t *, R5900Context *, Runtime *);

        constexpr uint32_t kFading = 0x7fd80e, kPressed = 0x7fd9d0, kRepeat = 0x7fda20;
        constexpr uint32_t kDecideMask = 0x7fd880, kCancelMask = 0x7fd882;
        constexpr uint16_t kUp = 0x10, kRight = 0x20, kDown = 0x40, kLeft = 0x80, kL1 = 0x400, kR1 = 0x800;
        constexpr uint32_t kInfoIds = 0x2b5af0;  // config_prm_select's message id per row (u16)
        constexpr uint32_t kLightPhase = 0x75d40e; // Light_csr_disp's last argument, as the game passes it
        constexpr uint32_t kText = 0xf0000, kTextEnd = 0xf8000; // a drawing's strings
        constexpr uint32_t kHelp = 0xf8000, kHelpSlot = 0x80;   // the help lines, one slot each
        constexpr uint16_t kHelpId = 0xef00;
        constexpr uint32_t kSeCursor = 0x100, kSeDecide = 0x101, kSeCancel = 0x103;
        constexpr int32_t kLayer = 0xfff9, kTextAttr = 0x53, kTextFont = 6; // the rows' text (dark, as Options')
        constexpr int32_t kTitleAttr = 3, kIconAttr = 0x23; // white (the Information line's); the button icons' (Controls')
        constexpr int32_t kRowsTop = 0x1c, kRowPitch = 0xf; // the rows' panels below the first (title) panel
        // More than nine rows (Video's eleven) closer together: at 0xf the last ran into the Information line.
        constexpr int32_t kTightPitch = 0xc;

        enum Page { Options, Video, Cheats, Warp, Items, Quit, PageCount };
        const char *const kTabs[PageCount] = {"Options", "Video", "Cheats", "Warp", "Items", "Quit"};
        const char *const kTitles[PageCount] = {"Options", "Video", "Cheats", "Warp", "Items", "Quit"};

        // (Language: the game's text, here as the tabs have no room for another page; it too waits for Apply.)
        enum VideoRow { Display, Resolution, RenderScale, AntiAliasing, TextureFilter, SharpPixels, FrameRate, Widescreen,
                        HudPlace, Language, Apply, VideoRows };
        const char *const kVideoLabels[VideoRows] = {"Display",        "Resolution",   "Render Scale", "Anti-Aliasing",
                                                     "Texture Filter", "Sharp Pixels", "Frame Rate",   "Widescreen",
                                                     "HUD Position",   "Language",     "Apply"};
        constexpr float kScales[] = {0.5f, 0.75f, 1.0f, 1.5f, 2.0f};
        constexpr int kSamples[] = {0, 2, 4, 8};
        constexpr int kSmoothing[] = {0, 1, 2, 4, 8, 16};

        constexpr cheats::Cheat kCheats[] = {cheats::Cheat::InfiniteHp, cheats::Cheat::InfiniteAp,
                                             cheats::Cheat::OneHitKills, cheats::Cheat::FreezeDCounter,
                                             cheats::Cheat::NoNoise};
        const char *const kCheatLabels[] = {"Infinite HP", "Infinite AP", "One-Hit Kills", "D-Counter Lock", "No Noise"};
        constexpr int kCheatToggles = 5, kCheatReset = 5, kCheatRows = 6; // the toggles, then the D-Counter's reset
        constexpr int32_t kOnX = 0xc0, kOffX = 0x108, kChoiceFrame = 0x22; // as Vibration's On / Off

        // Warp and Items: a label, then a value chosen by LEFT / RIGHT between arrows (wider than Video's: the
        // game's area and item names).
        enum WarpRow { WarpArea, WarpFrom, WarpGo, WarpRows };
        const char *const kWarpLabels[WarpRows] = {"Area", "From", "Warp"};
        enum ItemRow { ItemKind, ItemName, ItemCount, ItemGive, ItemRows };
        const char *const kItemLabels[ItemRows] = {"Kind", "Item", "Count", "Give"};
        const char *const kKinds[] = {"Items", "Weapons", "Armor", "Shields", "Key Items"};
        constexpr int kKindCount = 5, kMaxGive = 99;
        constexpr int32_t kListLeft = 0x46, kListCentre = 0xc3, kListRight = 0x13c;

        enum QuitRow { QuitCancel, QuitConfirm, QuitRows };

        // The Information line's text (Mess_adrs_get(kHelpId + n)).
        enum Help
        {
            HelpVideo, // + VideoRow
            HelpApplied = HelpVideo + VideoRows,
            HelpNoWindow,
            HelpCheats, // + the cheat's row
            HelpCancel = HelpCheats + kCheatRows,
            HelpQuit,
            HelpWarp, // + WarpRow
            HelpItems = HelpWarp + WarpRows, // + ItemRow
            HelpNoGame = HelpItems + ItemRows,
            HelpNoNames,
            HelpNote, // the last act's outcome (g_menu.note)
            HelpCount
        };
        const char *const kHelpText[HelpCount] = {
            "Window, full screen or borderless.",
            "The window's size in pixels.",
            "The 3D's resolution against the window.",
            "Smooths the 3D's edges.",
            "Smooths the textures seen at an angle.",
            "The HUD's and menus' pixels all one size.",
            "Above 60, frames drawn in between.",
            "The screen's shape, the 3D widened to it.",
            "Above 16:9: at the edges, or nearer in.",
            "The game's text: English or a translation.",
            "Apply and keep the settings above.",
            "Applied and kept.",
            "Video settings need the game's window.",
            "The party's HP kept at its maximum.",
            "The party's AP kept at its maximum.",
            "Any hit kills an enemy.",
            "The D-Counter does not rise.",
            "The areas' grainy noise filter left out.",
            "The D-Counter back to 0%.",
            "Back to the Options.",
            "Close the game: unsaved play is lost.",
            "Where to: the game's areas.",
            "Which way in: the area it is entered from.",
            "Made when the menu is closed. Save first.",
            "Items, weapons, armor, shields or key items.",
            "The item to give.",
            "How many: 10 to a stack.",
            "Into the inventory. Key items can skip events.",
            "Open this page from the camp menu (START).",
            "The names are not loaded yet.",
            "",
        };

        struct Menu
        {
            int page = Options;
            int cursor[PageCount] = {};
            video::Settings video; // the Video page's choices until Apply
            std::string language;  // the Language row's choice until Apply (bofdq::text's key)
            bool applied = false;  // Apply pressed since the last change
            size_t area = 0, entrance = 0; // Warp: the destination area (an index of g_areas), its entrance
            bool areaPicked = false;       // the area chosen since the page opened (else the one the game is in)
            int kind = 0, item = 1, count = 1;
            std::string note; // the Information line after Warp / Give, until the next move
        } g_menu;

        // The warp's destinations by area: each area's entrances (indexes of cheats::kWarps), in the areas' id order.
        struct Destination
        {
            uint16_t area;
            std::vector<size_t> warps;
        };
        const std::vector<Destination> &destinations()
        {
            static const std::vector<Destination> list = [] {
                std::vector<Destination> out;
                for (size_t i = 0; i < cheats::kWarpCount; ++i)
                {
                    const uint16_t to = cheats::kWarps[i].to;
                    auto at = std::find_if(out.begin(), out.end(), [&](const Destination &d) { return d.area == to; });
                    if (at == out.end())
                        out.push_back({to, {i}});
                    else
                        at->warps.push_back(i);
                }
                std::stable_sort(out.begin(), out.end(), [](const Destination &a, const Destination &b) {
                    return a.area < b.area; // X (0), then T (1), then E (2)
                });
                return out;
            }();
            return list;
        }

        // A game in progress: the screen is the camp menu's (its drawing seen last), not the title's.
        std::atomic<bool> g_camp{false};

        Access g_access;
        std::atomic<bool> g_quit{false};
        std::atomic<uint64_t> g_frame{0}, g_seen{0}; // frames ended; the last one the screen's input ran in

        uint16_t read16(const uint8_t *ram, uint32_t a)
        {
            uint16_t v;
            std::memcpy(&v, ram + a, 2);
            return v;
        }
        void write16(uint8_t *ram, uint32_t a, uint16_t v) { std::memcpy(ram + a, &v, 2); }

        // The screen was closed since the input last ran (or never opened): its pages start on Options again.
        void reopenCheck()
        {
            if (g_frame.load(std::memory_order_relaxed) > g_seen.load(std::memory_order_relaxed) + 2)
            {
                g_menu.page = Options;
                g_menu.cursor[Quit] = QuitCancel;
            }
        }

        // ---- Guest calls ------------------------------------------------------------------------------------------

        // fn(args in a0..t3) returning to `back`; false when guest code left meanwhile (the override returns at once).
        bool call(GuestFn fn, uint8_t *ram, R5900Context *ctx, Runtime *rt, uint32_t back,
                  std::initializer_list<int32_t> args)
        {
            int reg = 4;
            for (int32_t a : args)
                ctx->r[reg++].ud[0] = static_cast<uint64_t>(static_cast<int64_t>(a));
            ctx->r[31].ud[0] = back;
            fn(ram, ctx, rt);
            return ctx->pc == back && !ctx->leaving;
        }

        // A drawing's strings, in RAM for the game's calls.
        struct Text
        {
            uint8_t *ram;
            uint32_t next = kText;
            uint32_t put(const std::string &s)
            {
                const uint32_t n = static_cast<uint32_t>(s.size()) + 1;
                if (next + n > kTextEnd)
                    next = kText;
                const uint32_t at = next;
                std::memcpy(ram + at, s.c_str(), n);
                next = (next + n + 3) & ~3u;
                return at;
            }
        };

        // ---- The pages' contents ----------------------------------------------------------------------------------

        bool videoOpen() { return g_access.videoShared && g_access.videoPost && g_access.videoShared().open; }

        std::string format(const char *f, int v)
        {
            char text[32];
            std::snprintf(text, sizeof text, f, v);
            return text;
        }

        int nearest(const float *values, int count, float v)
        {
            int best = 0;
            for (int i = 1; i < count; ++i)
                if (std::fabs(values[i] - v) < std::fabs(values[best] - v))
                    best = i;
            return best;
        }
        int indexOf(const int *values, int count, int v)
        {
            for (int i = 0; i < count; ++i)
                if (values[i] == v)
                    return i;
            return 0;
        }

        // Widescreen's choices: 0 off, 1 16:9, then the engine's ultrawide shapes (21:9, 32:9, 48:9).
        // (Named here: video::ultrawideName is in the window's library, which the headless program does not link.)
        const char *const kShapeNames[] = {"Off", "16:9", "21:9", "32:9", "48:9"};
        constexpr int kShapes = 5;
        int shapeOf(const video::Settings &g) { return g.widescreen ? 1 + std::clamp(g.widescreenUltrawide, 0, kShapes - 2) : 0; }

        std::string videoValue(int row, const video::Settings &g, const video::Shared &shared)
        {
            switch (row)
            {
            case Display:
                return g.mode == video::WindowMode::Fullscreen   ? "Full Screen"
                       : g.mode == video::WindowMode::Borderless ? "Borderless"
                                                                 : "Window";
            case Resolution:
                if (g.mode == video::WindowMode::Borderless)
                    return format("%d", shared.monitor.first) + "x" + format("%d", shared.monitor.second);
                return format("%d", g.width) + "x" + format("%d", g.height);
            case RenderScale:
                return format("%d%%", static_cast<int>(std::lround(g.renderScale * 100)));
            case AntiAliasing:
                return g.antiAliasing ? format("%dx", g.antiAliasing) : "Off";
            case TextureFilter:
                return g.textureSmoothing == 0 ? "Off" : g.textureSmoothing == 1 ? "Trilinear" : format("%dx", g.textureSmoothing);
            case SharpPixels:
                return g.sharpPixels ? "On" : "Off";
            case FrameRate:
                return g.frameRate >= bozo::render::Renderer::kFrameRateUnlimited ? "Unlimited"
                       : g.frameRate == 0 ? "60" : g.frameRate < 0 ? format("%d Hz", shared.monitorRefresh) : format("%d", g.frameRate);
            case Widescreen:
                return kShapeNames[shapeOf(g)];
            case HudPlace:
                return shapeOf(g) < 2 ? "-" : g.widescreenHud16x9 ? "16:9 Area" : "Edges";
            case Language:
                for (const bofdq::text::Language &l : bofdq::text::languages())
                    if (l.key == g_menu.language)
                        return l.name;
                return g_menu.language;
            }
            return "";
        }

        // LEFT / RIGHT on a Video row: false when nothing changed.
        bool stepVideo(int row, int way)
        {
            const video::Shared shared = g_access.videoShared();
            video::Settings &g = g_menu.video;
            const video::Settings before = g;
            switch (row)
            {
            case Display:
                g.mode = static_cast<video::WindowMode>((static_cast<int>(g.mode) + 3 + way) % 3);
                break;
            case Resolution:
            {
                const auto &sizes = shared.resolutions;
                if (g.mode == video::WindowMode::Borderless || sizes.empty())
                    return false;
                const int n = static_cast<int>(sizes.size());
                int at = -1;
                for (int i = 0; i < n; ++i)
                    if (sizes[i] == std::pair{g.width, g.height})
                        at = i;
                at = at < 0 ? (way > 0 ? 0 : n - 1) : std::clamp(at + way, 0, n - 1);
                g.width = sizes[at].first, g.height = sizes[at].second;
                break;
            }
            case RenderScale:
                g.renderScale = kScales[std::clamp(nearest(kScales, 5, g.renderScale) + way, 0, 4)];
                break;
            case AntiAliasing:
                g.antiAliasing = kSamples[std::clamp(indexOf(kSamples, 4, g.antiAliasing) + way, 0, 3)];
                break;
            case TextureFilter:
                g.textureSmoothing = kSmoothing[std::clamp(indexOf(kSmoothing, 6, g.textureSmoothing) + way, 0, 5)];
                break;
            case FrameRate:
            {
                std::vector<int> rates = {0, -1};
                if (shared.applied.frameRate > 0)
                    rates.push_back(shared.applied.frameRate);
                const int n = static_cast<int>(rates.size());
                int at = 0;
                for (int i = 0; i < n; ++i)
                    if (rates[i] == g.frameRate)
                        at = i;
                g.frameRate = rates[((at + way) % n + n) % n];
                break;
            }
            case SharpPixels:
                g.sharpPixels = !g.sharpPixels;
                break;
            case Widescreen:
            {
                const int shape = std::clamp(shapeOf(g) + way, 0, kShapes - 1);
                g.widescreen = shape != 0;
                g.widescreenUltrawide = std::max(0, shape - 1);
                if (shape == 1)
                    g.widescreen16x10 = false;
                break;
            }
            case HudPlace:
                if (shapeOf(g) < 2)
                    return false;
                g.widescreenHud16x9 = !g.widescreenHud16x9;
                break;
            case Language:
            {
                const std::vector<bofdq::text::Language> all = bofdq::text::languages();
                const int n = static_cast<int>(all.size());
                int at = 0;
                for (int i = 0; i < n; ++i)
                    if (all[i].key == g_menu.language)
                        at = i;
                const std::string next = all[((at + way) % n + n) % n].key;
                if (next == g_menu.language)
                    return false;
                g_menu.language = next;
                g_menu.applied = false;
                return true;
            }
            default:
                return false;
            }
            const bool changed = g.mode != before.mode || g.width != before.width || g.height != before.height ||
                                 g.renderScale != before.renderScale || g.antiAliasing != before.antiAliasing ||
                                 g.textureSmoothing != before.textureSmoothing || g.frameRate != before.frameRate ||
                                 shapeOf(g) != shapeOf(before) || g.widescreenHud16x9 != before.widescreenHud16x9 ||
                                 g.sharpPixels != before.sharpPixels;
            if (changed)
                g_menu.applied = false;
            return changed;
        }

        int rowCount(int page)
        {
            switch (page)
            {
            case Video:
                return VideoRows;
            case Cheats:
                return kCheatRows;
            case Warp:
                return WarpRows;
            case Items:
                return ItemRows;
            case Quit:
                return QuitRows;
            }
            return 0;
        }

        // An item the Items page offers: a name of the game's, not a "-" placeholder.
        bool offered(int kind, int id)
        {
            const std::string n = cheats::itemName(static_cast<uint8_t>(kind), static_cast<uint8_t>(id));
            return !n.empty() && n[0] != '-';
        }
        // The next offered item of the kind from `id` on, `way` +1 / -1, wrapping; `id` when there is none.
        int stepItem(int kind, int id, int way)
        {
            const int ids = static_cast<int>(cheats::itemCount(static_cast<uint8_t>(kind)));
            for (int i = 1, at = id; ids > 1 && i < ids; ++i)
            {
                at = (at - 1 + way + (ids - 1)) % (ids - 1) + 1; // 1 .. ids - 1
                if (offered(kind, at))
                    return at;
            }
            return id;
        }
        bool namesLoaded() { return cheats::itemCount(static_cast<uint8_t>(g_menu.kind)) > 1; }

        // The Warp page's area: the one chosen, or the one the game is in.
        size_t warpArea()
        {
            const auto &list = destinations();
            if (!g_menu.areaPicked)
            {
                const uint16_t now = cheats::area();
                for (size_t i = 0; i < list.size(); ++i)
                    if (list[i].area == now)
                        return i;
            }
            return std::min(g_menu.area, list.empty() ? 0 : list.size() - 1);
        }

        int help(int page, int row)
        {
            if (!g_menu.note.empty() && (page == Warp || page == Items))
                return HelpNote;
            switch (page)
            {
            case Video:
                if (!videoOpen())
                    return HelpNoWindow;
                return row == Apply && g_menu.applied ? HelpApplied : HelpVideo + row;
            case Cheats:
                return HelpCheats + row;
            case Warp:
                return !g_camp.load(std::memory_order_relaxed) ? HelpNoGame : HelpWarp + row;
            case Items:
                return !g_camp.load(std::memory_order_relaxed) ? HelpNoGame : !namesLoaded() ? HelpNoNames : HelpItems + row;
            case Quit:
                return row == QuitCancel ? HelpCancel : HelpQuit;
            }
            return 0;
        }

        void openPage(int page)
        {
            g_menu.page = page;
            g_menu.note.clear();
            if (page == Video && videoOpen())
            {
                g_menu.video = g_access.videoShared().applied;
                g_menu.language = bofdq::text::language();
                g_menu.applied = false;
            }
            if (page == Warp)
            {
                g_menu.areaPicked = false;
                g_menu.area = warpArea();
                g_menu.entrance = 0;
            }
            if (page == Items && !offered(g_menu.kind, g_menu.item))
                g_menu.item = stepItem(g_menu.kind, g_menu.item, 1);
            if (page == Quit)
                g_menu.cursor[Quit] = QuitCancel;
        }

        // A page's buttons; returns the sound to play (0 none).
        uint32_t pageInput(uint16_t pressed, uint16_t repeat, uint16_t decide, uint16_t cancel)
        {
            const int page = g_menu.page;
            int &cursor = g_menu.cursor[page];
            if (pressed & cancel)
            {
                g_menu.page = Options;
                return kSeCancel;
            }
            const int rows = rowCount(page);
            if (repeat & (kUp | kDown))
            {
                cursor = (cursor + ((repeat & kUp) ? rows - 1 : 1)) % rows;
                g_menu.note.clear();
                return kSeCursor;
            }
            const int way = (repeat & kRight) ? 1 : (repeat & kLeft) ? -1 : 0;
            const bool chosen = (pressed & decide) != 0;
            if ((page == Warp || page == Items) && (way || chosen))
                g_menu.note.clear();
            switch (page)
            {
            case Video:
                if (!videoOpen())
                    return 0;
                if (cursor == Apply)
                {
                    if (!chosen)
                        return 0;
                    // The window takes the choices at its next frame and keeps them in video.ini. Borderless keeps
                    // the window's size to come back to.
                    video::Settings next = g_menu.video;
                    const video::Shared shared = g_access.videoShared();
                    if (next.mode == video::WindowMode::Borderless)
                        next.width = shared.applied.width, next.height = shared.applied.height;
                    g_access.videoPost(next, true);
                    if (g_menu.language != bofdq::text::language())
                        bofdq::text::setLanguage(g_menu.language, true);
                    g_menu.video = next;
                    g_menu.applied = true;
                    return kSeDecide;
                }
                return way && stepVideo(cursor, way) ? kSeCursor : 0;
            case Cheats:
            {
                if (cursor == kCheatReset)
                {
                    if (!chosen)
                        return 0;
                    cheats::setDCounter(0);
                    return kSeDecide;
                }
                const cheats::Cheat c = kCheats[cursor];
                const bool on = cheats::enabled(c);
                const bool want = chosen ? !on : way < 0 ? true : way > 0 ? false : on; // On left, Off right
                if (want == on)
                    return 0;
                cheats::setEnabled(c, want);
                return kSeCursor;
            }
            case Warp:
            {
                const auto &list = destinations();
                if (!g_camp.load(std::memory_order_relaxed) || list.empty())
                    return 0;
                const size_t n = list.size(), at = warpArea();
                const size_t ways = list[at].warps.size();
                if (cursor == WarpArea && way)
                {
                    g_menu.area = (at + n + static_cast<size_t>(way > 0 ? 1 : n - 1)) % n;
                    g_menu.areaPicked = true;
                    g_menu.entrance = 0;
                    return kSeCursor;
                }
                if (cursor == WarpFrom && way && ways > 1)
                {
                    g_menu.entrance = (std::min(g_menu.entrance, ways - 1) + ways + (way > 0 ? 1 : ways - 1)) % ways;
                    return kSeCursor;
                }
                if (cursor == WarpGo && chosen)
                {
                    cheats::requestWarp(list[at].warps[std::min(g_menu.entrance, ways - 1)]);
                    g_menu.note = "Warp set: made when the menu is closed.";
                    return kSeDecide;
                }
                return 0;
            }
            case Items:
            {
                if (!g_camp.load(std::memory_order_relaxed))
                    return 0;
                if (cursor == ItemKind && way)
                {
                    g_menu.kind = (g_menu.kind + kKindCount + way) % kKindCount;
                    g_menu.item = offered(g_menu.kind, 1) ? 1 : stepItem(g_menu.kind, 1, 1);
                    return kSeCursor;
                }
                if (!namesLoaded())
                    return 0;
                if (cursor == ItemName && way)
                {
                    const int next = stepItem(g_menu.kind, g_menu.item, way);
                    if (next == g_menu.item)
                        return 0;
                    g_menu.item = next;
                    return kSeCursor;
                }
                if (cursor == ItemCount && way)
                {
                    const int next = std::clamp(g_menu.count + way, 1, kMaxGive);
                    if (next == g_menu.count)
                        return 0;
                    g_menu.count = next;
                    return kSeCursor;
                }
                if (cursor == ItemGive && chosen && offered(g_menu.kind, g_menu.item))
                {
                    cheats::giveItem(static_cast<uint8_t>(g_menu.kind), static_cast<uint8_t>(g_menu.item), g_menu.count);
                    g_menu.note = "Given: " +
                                  cheats::itemName(static_cast<uint8_t>(g_menu.kind), static_cast<uint8_t>(g_menu.item)) +
                                  " x" + std::to_string(g_menu.count) + ".";
                    return kSeDecide;
                }
                return 0;
            }
            case Quit:
                if (!chosen)
                    return 0;
                if (cursor == QuitCancel)
                {
                    g_menu.page = Options;
                    return kSeCancel;
                }
                g_quit.store(true, std::memory_order_relaxed);
                return kSeDecide;
            }
            return 0;
        }

        // ---- The overrides ----------------------------------------------------------------------------------------

        void configPrmSelect(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t task = ctx->r[4].uw[0];
            reopenCheck();
            g_seen.store(g_frame.load(std::memory_order_relaxed), std::memory_order_relaxed);
            const bool fading = ram[kFading] != 0;
            const uint16_t pressed = read16(ram, kPressed), repeat = read16(ram, kRepeat);
            uint32_t se = 0;
            if (!fading && (pressed & (kL1 | kR1)) && (pressed & (kL1 | kR1)) != (kL1 | kR1))
            {
                openPage((g_menu.page + ((pressed & kR1) ? 1 : PageCount - 1)) % PageCount);
                se = kSeCursor;
            }
            else if (g_menu.page == Options)
            {
                config_prm_select_0x26b8f0(ram, ctx, rt); // the game's own rows
                return;
            }
            else if (!fading)
                se = pageInput(pressed, repeat, read16(ram, kDecideMask), read16(ram, kCancelMask));
            const int row = static_cast<int8_t>(ram[task + 8]);
            write16(ram, task + 0x14,
                    g_menu.page == Options ? read16(ram, kInfoIds + 2u * static_cast<uint32_t>(std::clamp(row, 0, 7)))
                                           : static_cast<uint16_t>(kHelpId + help(g_menu.page, g_menu.cursor[g_menu.page])));
            if (se)
            {
                ctx->r[4].ud[0] = se;
                Se_call_0x12c100(ram, ctx, rt); // the last act: it returns to the override's caller
                return;
            }
            ctx->pc = ctx->r[31].uw[0];
        }

        void messAdrsGet(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t id = ctx->r[4].uw[0] & 0xffffu;
            if (id >= kHelpId && id < kHelpId + HelpCount)
            {
                const uint32_t at = kHelp + (id - kHelpId) * kHelpSlot;
                const char *s = id - kHelpId == HelpNote ? g_menu.note.c_str() : kHelpText[id - kHelpId];
                const size_t n = std::min<size_t>(std::strlen(s), kHelpSlot - 1);
                std::memcpy(ram + at, s, n);
                ram[at + n] = 0;
                ctx->r[2].ud[0] = at;
                ctx->pc = ctx->r[31].uw[0];
                return;
            }
            Mess_adrs_get_0x147d20(ram, ctx, rt); // a leaf: it returns here, v0 the message
            ctx->r[2].ud[0] = bofdq::text::translate(ram, static_cast<uint16_t>(id), ctx->r[2].uw[0]);
        }

        // Get_name_str2 (0x167850): an item's, a weapon's, an armor's, a shield's, a key item's or a skill's name (a0 & 7:
        // the kind, 0-5; a1: its number) copied to the frame's strings (gp - 0x6e14, from 0x550fc0 each frame), a level
        // after it (a2: Mess_adrs_get(0x8120 + a2)), or the unidentified's name (Mikantei_check: Mess_adrs_get(0xb0ef)).
        // It reads the name from the common text's table itself (bank kind + 2), not through Mess_adrs_get: the battle's
        // lists (Ryu's skills, Nina's magic, the items) stayed English under a translation. The override lets the game
        // make its copy, then puts the translation's name in the English one's place, the level kept after it, and
        // moves the strings' end by the difference. Returns v0, the copy.
        void getNameStr2(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            constexpr uint32_t kCommon = 0x1150000, kRam = 0x2000000;
            const uint32_t kind = ctx->r[4].uw[0] & 7u, number = ctx->r[5].uw[0] & 0xffu;
            const uint32_t strings = ctx->r[28].uw[0] - 0x6e14u;
            Get_name_str2_0x167850(ram, ctx, rt);
            if (kind >= 6 || ctx->leaving)
                return;
            auto u16 = [&](uint32_t a) { uint16_t v; std::memcpy(&v, ram + a, 2); return v; };
            const uint32_t table = kCommon + (u16(kCommon + 8 + 4 * kind) & ~1u);
            const uint32_t english = table + u16(table + 2 * number);
            const uint32_t text = bofdq::text::translate(ram, static_cast<uint16_t>((kind + 2) << 12 | number), english);
            const uint32_t copy = ctx->r[2].uw[0] & 0x1ffffffu;
            if (text == english || english >= kRam || text >= kRam || copy >= kRam - 0x200)
                return;
            auto length = [&](uint32_t a, size_t most) {
                size_t k = 0;
                while (k < most && ram[a + k] != 0)
                    ++k;
                return k;
            };
            const size_t n = length(english, 0x100), made = length(copy, 0x200);
            if (made < n || std::memcmp(ram + copy, ram + english, n) != 0)
                return; // not the name (the unidentified's)
            uint32_t end;
            std::memcpy(&end, ram + strings, 4);
            const std::string level(reinterpret_cast<const char *>(ram + copy + n), made - n);
            const std::string mine = reinterpret_cast<const char *>(ram + text) + level;
            if (mine.size() >= 0x200 || (end & 0x1ffffffu) < copy + made)
                return;
            std::memcpy(ram + copy, mine.c_str(), mine.size() + 1);
            end += static_cast<uint32_t>(mine.size()) - static_cast<uint32_t>(made);
            std::memcpy(ram + strings, &end, 4);
        }

        // Get_iname_str (0x1682b0): the name the text's {17 kind number} code and the lists show, by kind (a0: an item's,
        // ..., an area's, an enemy's or a boss's record) and number (a1). An enemy's is the start of its record, given in
        // the translation's language when it has it (bofdq_text.cpp: enemyName).
        void getInameStr(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            Get_iname_str_0x1682b0(ram, ctx, rt);
            if (!ctx->leaving)
                ctx->r[2].ud[0] = bofdq::text::enemyName(ram, ctx->r[2].uw[0]);
        }

        // Winprint_str (0x1375e0): a string (t1) copied into a window's text. The enemy panel (Analyze, a Profile: profile_disp
        // 0x17cc60) gives it the enemy's status in the battle, whose start is the name: the translation's instead.
        void winprintStr(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            ctx->r[9].ud[0] = bofdq::text::enemyName(ram, ctx->r[9].uw[0]);
            Winprint_str_0x1375e0(ram, ctx, rt);
        }

        // Str_n_copy (0x137360): a string (a2) copied into a message's slot ({05 n}). A battle's notices (btl_caution_disp,
        // 0x1755d0: "Extra Turn for ...") give it an enemy's record for its name: the translation's instead.
        void strNCopy(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            ctx->r[6].ud[0] = bofdq::text::enemyName(ram, ctx->r[6].uw[0]);
            Str_n_copy_0x137360(ram, ctx, rt);
        }

        // Sce_pixel_trans (0x226200): a picture's upload from RAM (a1 its pixels, a2 x a3 of them, t0 the format: 0x13
        // 8 bits, 0x14 4 bits). A caption drawn as a picture is uploaded in the translation's language when it has it
        // (bofdq_text.cpp: picture()): a1 points at the language's copy, the game's own left as it is.
        void scePixelTrans(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t w = ctx->r[6].uw[0], h = ctx->r[7].uw[0], psm = ctx->r[8].uw[0];
            const uint32_t size = psm == 0x13 ? w * h : psm == 0x14 ? w * h / 2 : 0;
            if (size != 0 && w <= 1024 && h <= 1024)
                ctx->r[5].ud[0] = bofdq::text::picture(ram, ctx->r[5].uw[0], size);
            Sce_pixel_trans_0x226200(ram, ctx, rt);
        }

        // Get_font_width (0x138f30): a character's width from the game's table (0x28bd90 + c) for 0x20-0x7a, a whole
        // cell (16) for any other. The font also has Latin-1's letters, which the translations print (bofdq_text.cpp):
        // each takes its plain letter's width ("é" as "e"). A leaf: it returns here, v0 the width.
        void getFontWidth(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            const uint64_t c = ctx->r[4].ud[0];
            if (const uint8_t plain = bofdq::text::widthOf(static_cast<uint8_t>(c)))
                ctx->r[4].ud[0] = plain;
            Get_font_width_0x138f30(ram, ctx, rt);
            ctx->r[4].ud[0] = c;
        }

        // A page drawn as the game draws Options. Returns false when guest code left (the override returns at once).
        struct Drawing
        {
            uint8_t *ram;
            R5900Context *ctx;
            Runtime *rt;
            uint32_t back, window;
            int32_t x, y, w;
            Text text;

            bool print(int32_t px, int32_t py, const std::string &s, int32_t attr = kTextAttr)
            {
                return call(Winprint_str_0x1375e0, ram, ctx, rt, back,
                            {static_cast<int32_t>(window), px, py, attr, kTextFont, static_cast<int32_t>(text.put(s))});
            }
            // The string's width in the game's font (-1 when guest code left).
            int32_t width(const std::string &s)
            {
                const uint32_t at = text.put(s);
                if (!call(Mess_str_width_get2_0x138e50, ram, ctx, rt, back, {static_cast<int32_t>(at)}))
                    return -1;
                return ctx->r[2].sw[0];
            }
            bool printCentred(int32_t cx, int32_t py, const std::string &s, int32_t attr = kTextAttr)
            {
                const int32_t sw = width(s);
                return sw >= 0 && print(cx - sw / 2, py, s, attr);
            }
            bool panel(int32_t type, int32_t py, int32_t h)
            {
                return call(Window_disp_0x131980, ram, ctx, rt, back, {type, x, py, w, h, kLayer, 5});
            }
            bool light(int32_t py, int32_t lw)
            {
                return call(Light_csr_disp_0x144930, ram, ctx, rt, back, {x + 5, py, lw, 8, kLayer, ram[kLightPhase]});
            }
            bool frame(int32_t px, int32_t py, int32_t fw)
            {
                return call(Waku_csr_disp_0x144b30, ram, ctx, rt, back, {px, py, fw, 8, kLayer, 0});
            }
            static int32_t pitch() { return rowCount(g_menu.page) > 9 ? kTightPitch : kRowPitch; }
            int32_t rowY(int row) const { return y + kRowsTop + row * pitch() + (pitch() - 7) / 2; } // a row's text
            // The tabs' centres and widths: their words at their widths in the game's font, the space left shared
            // between them evenly (six words: even slots would run them together). False when guest code left.
            int32_t tabCentre[PageCount] = {}, tabWidth[PageCount] = {};
            bool tabs()
            {
                int32_t sum = 0;
                for (int i = 0; i < PageCount; ++i)
                {
                    if ((tabWidth[i] = width(kTabs[i])) < 0)
                        return false;
                    sum += tabWidth[i];
                }
                const int32_t left = x + 8, gap = std::max(4, (w - 16 - sum) / (PageCount - 1));
                for (int i = 0, at = left; i < PageCount; at += tabWidth[i] + gap, ++i)
                    tabCentre[i] = at + tabWidth[i] / 2;
                return true;
            }

            // An area's name as the game shows it ("Old Waste Shaft 6F": Area_name_msg_id_get, then the game's own
            // Mess_adrs_get), else its id ("X001"). False when guest code left.
            bool areaLabel(uint16_t area, std::string &out)
            {
                out = cheats::areaName(area);
                if (!call(Area_name_msg_id_get_0x147e50, ram, ctx, rt, back, {area}))
                    return false;
                const int32_t id = ctx->r[2].sw[0];
                if (!call(Mess_adrs_get_0x147d20, ram, ctx, rt, back, {id}))
                    return false;
                const uint32_t at = ctx->r[2].uw[0] & 0x1ffffffu;
                std::string name;
                for (uint32_t i = 0; i < 40 && at + i < 0x2000000u; ++i)
                {
                    const char c = static_cast<char>(ram[at + i]);
                    if (c == 0)
                        break;
                    if (c < 0x20 || c > 0x7e)
                        return true; // not a name: the id stays
                    name += c;
                }
                if (!name.empty())
                    out = name;
                return true;
            }

            // A row's value between arrows (the arrows on the cursor's row when there is a choice).
            bool listValue(int row, const std::string &value, bool arrows)
            {
                if (!printCentred(x + kListCentre, rowY(row), value))
                    return false;
                return !arrows || (print(x + kListLeft, rowY(row), "<") && print(x + kListRight, rowY(row), ">"));
            }

            // The L1 and R1 icons on each side of the title's sheet: the game's own button glyphs, as Controls prints
            // them (colour 2, glyph 0x66 L1, 0x68 R1).
            bool signs()
            {
                return print(x + w / 2 - 0x27 - 0x16, y + 7, std::string("\x03\x02\x11\x66\x00\x04", 6), kIconAttr) &&
                       print(x + w / 2 + 0x27 + 6, y + 7, std::string("\x03\x02\x11\x68\x00\x04", 6), kIconAttr);
            }

            bool panels()
            {
                const int page = g_menu.page;
                if (!panel(4, y + 8, 0x14))
                    return false;
                for (int i = 0; i < rowCount(page); ++i)
                    if (!panel(2, y + kRowsTop + i * pitch(), pitch()))
                        return false;
                if (!call(Window_title_sheet_0x133a20, ram, ctx, rt, back, {x + w / 2 - 0x27, y + 8, 0x4e, kLayer, 2, 5}))
                    return false;
                if (!printCentred(x + w / 2, y + 7, kTitles[page], kTitleAttr) || !signs())
                    return false;
                if (!tabs())
                    return false;
                for (int i = 0; i < PageCount; ++i)
                    if (!print(tabCentre[i] - tabWidth[i] / 2, y + 0x11, kTabs[i]))
                        return false;
                switch (page)
                {
                case Video:
                {
                    const bool open = videoOpen();
                    const video::Shared shared = open ? g_access.videoShared() : video::Shared{};
                    for (int i = 0; i < VideoRows; ++i)
                    {
                        if (i == Apply)
                        {
                            if (!printCentred(x + w / 2, rowY(i), kVideoLabels[i]))
                                return false;
                            continue;
                        }
                        if (!print(x + 8, rowY(i), kVideoLabels[i]) ||
                            !printCentred(x + 0xf0, rowY(i), open ? videoValue(i, g_menu.video, shared) : "-"))
                            return false;
                    }
                    const int c = g_menu.cursor[Video];
                    const bool steps = open && c != Apply && !(c == Resolution && g_menu.video.mode == video::WindowMode::Borderless) &&
                                       !(c == HudPlace && shapeOf(g_menu.video) < 2);
                    if (steps && (!print(x + 0xa8, rowY(c), "<") || !print(x + 0x132, rowY(c), ">")))
                        return false;
                    break;
                }
                case Cheats:
                {
                    for (int i = 0; i < kCheatToggles; ++i)
                        if (!print(x + 8, rowY(i), kCheatLabels[i]) || !print(x + kOnX, rowY(i), "On") ||
                            !print(x + kOffX, rowY(i), "Off"))
                            return false;
                    char value[32];
                    std::snprintf(value, sizeof value, "%d.%02d%%", cheats::dCounter() / 100, cheats::dCounter() % 100);
                    if (!print(x + 8, rowY(kCheatReset), "D-Counter") || !print(x + kOnX, rowY(kCheatReset), value) ||
                        !print(x + kOffX, rowY(kCheatReset), "Reset"))
                        return false;
                    break;
                }
                case Warp:
                {
                    const int c = g_menu.cursor[Warp];
                    for (int i = 0; i < WarpRows; ++i)
                        if (i != WarpGo && !print(x + 8, rowY(i), kWarpLabels[i]))
                            return false;
                    if (!printCentred(x + w / 2, rowY(WarpGo), kWarpLabels[WarpGo]))
                        return false;
                    const auto &list = destinations();
                    if (!g_camp.load(std::memory_order_relaxed) || list.empty())
                    {
                        if (!listValue(WarpArea, "-", false) || !listValue(WarpFrom, "-", false))
                            return false;
                        break;
                    }
                    const Destination &d = list[warpArea()];
                    const cheats::Warp &to = cheats::kWarps[d.warps[std::min(g_menu.entrance, d.warps.size() - 1)]];
                    std::string area, from;
                    if (!areaLabel(d.area, area) || !areaLabel(to.from, from))
                        return false;
                    if (to.from == to.to)
                        from = "Inside";
                    if (!listValue(WarpArea, area, c == WarpArea) ||
                        !listValue(WarpFrom, from, c == WarpFrom && d.warps.size() > 1))
                        return false;
                    break;
                }
                case Items:
                {
                    const int c = g_menu.cursor[Items];
                    for (int i = 0; i < ItemRows; ++i)
                        if (i != ItemGive && !print(x + 8, rowY(i), kItemLabels[i]))
                            return false;
                    if (!printCentred(x + w / 2, rowY(ItemGive), kItemLabels[ItemGive]))
                        return false;
                    const bool game = g_camp.load(std::memory_order_relaxed), names = game && namesLoaded();
                    const std::string name =
                        names ? cheats::itemName(static_cast<uint8_t>(g_menu.kind), static_cast<uint8_t>(g_menu.item)) : "-";
                    if (!listValue(ItemKind, game ? kKinds[g_menu.kind] : "-", game && c == ItemKind) ||
                        !listValue(ItemName, name, names && c == ItemName) ||
                        !listValue(ItemCount, names ? std::to_string(g_menu.count) : "-", names && c == ItemCount))
                        return false;
                    break;
                }
                case Quit:
                    if (!printCentred(x + w / 2, rowY(QuitCancel), "Cancel") ||
                        !printCentred(x + w / 2, rowY(QuitConfirm), "Quit Game"))
                        return false;
                    break;
                }
                return true;
            }

            bool cursors()
            {
                const int page = g_menu.page, c = g_menu.cursor[page];
                const bool wide = (page == Video && c == Apply) || page == Quit || (page == Warp && c == WarpGo) ||
                                  (page == Items && c == ItemGive);
                const bool label = page == Warp || page == Items; // short labels: the values start at kListLeft
                if (!light(rowY(c), wide ? 0x144 : label ? 0x3c : 0x96))
                    return false;
                if (!tabs() || !frame(tabCentre[page] - tabWidth[page] / 2 - 3, y + 0x10, tabWidth[page] + 6))
                    return false;
                if (page == Cheats)
                    for (int i = 0; i < kCheatToggles; ++i)
                        if (!frame(x + (cheats::enabled(kCheats[i]) ? kOnX : kOffX) - 1, rowY(i) - 1, kChoiceFrame))
                            return false;
                return true;
            }
        };

        void configTrans(uint8_t *ram, R5900Context *ctx, Runtime *rt, GuestFn original)
        {
            reopenCheck();
            const uint32_t window = ctx->r[4].uw[0], back = ctx->r[31].uw[0];
            const bool cursorHalf = read16(ram, window + 0xe) != 0;
            if (g_menu.page == Options && cursorHalf)
            {
                original(ram, ctx, rt);
                return;
            }
            Drawing d{ram, ctx, rt, back, window, static_cast<int16_t>(read16(ram, window + 0x14)),
                      static_cast<int16_t>(read16(ram, window + 0x16)), static_cast<int16_t>(read16(ram, window + 0x18)),
                      Text{ram}};
            if (g_menu.page == Options)
            {
                if (call(original, ram, ctx, rt, back, {static_cast<int32_t>(window)}))
                    d.signs();
                return; // (ctx->pc: back, or where guest code goes on)
            }
            if (cursorHalf ? d.cursors() : d.panels())
                ctx->pc = back;
        }

        void titleConfigTrans(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            g_camp.store(false, std::memory_order_relaxed);
            configTrans(ram, ctx, rt, win02_config_trans0_0x1b5900);
        }
        void campConfigTrans(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            g_camp.store(true, std::memory_order_relaxed);
            configTrans(ram, ctx, rt, win04_config_trans0_0x1c7350);
        }
    } // namespace

    void setAccess(Access access) { g_access = std::move(access); }

    void install(bozo::port::Registry &r)
    {
        r.registerFunction(0x26b8f0, configPrmSelect);  // config_prm_select
        r.registerFunction(0x1b5900, titleConfigTrans); // win02_config_trans0
        r.registerFunction(0x1c7350, campConfigTrans);  // win04_config_trans0
        r.registerFunction(0x147d20, messAdrsGet);      // Mess_adrs_get
        r.registerFunction(0x138f30, getFontWidth);     // Get_font_width
        r.registerFunction(0x167850, getNameStr2);      // Get_name_str2
        r.registerFunction(0x1682b0, getInameStr);      // Get_iname_str
        r.registerFunction(0x1375e0, winprintStr);      // Winprint_str
        r.registerFunction(0x137360, strNCopy);         // Str_n_copy
        r.registerFunction(0x226200, scePixelTrans);    // Sce_pixel_trans
    }

    void frame() { g_frame.fetch_add(1, std::memory_order_relaxed); }

    bool takeQuitRequest() { return g_quit.exchange(false, std::memory_order_relaxed); }
} // namespace bofdq::menu
