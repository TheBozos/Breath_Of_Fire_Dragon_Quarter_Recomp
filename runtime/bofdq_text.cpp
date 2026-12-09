// Translations: the game's messages in another language (bofdq_text.h; docs/TRANSLATIONS.md).
//
// Every message the game shows comes from Mess_adrs_get(id) (0x147d20): the id's top 4 bits pick a block of text in
// RAM and its low 12 bits a u16 offset in that block's table, the message at the table plus the offset:
//   0x0nnn  the scene's text (dialogue, signs: a table at 0x1ead000, loaded with a story event and kept until the
//           next, across areas),
//   0x1nnn-0xannn  the game's common text (INIT.EMI's block at 0x1150000: a u32 table offset per bank at +4 x bank:
//           1 common phrases, 2 items, 3 weapons, 4 armor, 5 shields, 6 key items, 7 skills, 8 abilities, 9 battle,
//           0xa the areas' names),
//   0xbnnn-0xdnnn  a second block at 0x1160000 (0xb and 0xc: a u16 table offset at +4 and +8, 0xd: the table at +0).
// A translation's files are named after them: "scene/1A2B3C4D" (the CRC-32 of the scene's block up to its table's
// highest offset: the same on every copy of the disc; the export notes the area it was first read in), "system",
// "extra"; a message's key is its id in 4 hex digits.
//
// The text: bytes 0x20-0x7a are the font's characters (Get_font_width has widths for those only); 0x01 is a line's
// end; the other bytes below 0x20 are codes, some followed by parameters (any byte, a zero too: 0x11 x 0), e.g. 0x03 a
// colour, 0x07 a speaker's settings, 0x13 a pause, 0x02 the next box. A file writes the line's end as "\n" and every
// other byte outside the characters in braces, in hex, a code with its parameters together: "{07 06 3F 7D}". A
// character the font lacks is written as the nearest it has ("œ" as "oe"). The font also has Latin-1's letters
// (0xa1 ¡, 0xbf ¿, 0xc0-0xff À to ÿ: the USA game never prints them), drawn as their bytes; Get_font_width's override
// (bofdq_menu.cpp) gives each its plain letter's width (widthOf).
//
// Pictures: a few story captions are pictures of text (the opening's narration, "I'll choose you!", Chetyre's last
// words), uploaded from RAM by Sce_pixel_trans (0x226200). The official translations bring each in their language
// (tools/bofdq_text_pictures.py: official_<language>.pictures, the English picture's CRC-32 and the language's pixels
// in the same layout); Sce_pixel_trans's override (bofdq_menu.cpp) asks picture() and uploads the language's copy, put
// in the same spare RAM as the messages, after them. The game's own pictures stay as they are.
#include "bofdq_text.h"

#include "bofdq_cheats.h"

#include "bozo/text/translation.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>

namespace bofdq::text
{
    namespace
    {
        constexpr uint32_t kAreaText = 0x1ead000, kCommonText = 0x1150000, kExtraText = 0x1160000;
        constexpr uint32_t kArea = 0x76d380;                         // the area (u16: 0x0nnn X, 0x1nnn T)
        constexpr uint32_t kFingerprint = 0x200;                     // a scene's first bytes, to see it change
        constexpr uint32_t kArena = 0x20000, kArenaEnd = 0xf0000;     // RAM nothing uses (zero in the field, battles)
        constexpr uint32_t kRam = 0x2000000, kLongest = 0x2000;

        // The parameters after a code (the rest: none).
        int parameters(uint8_t code)
        {
            switch (code)
            {
            case 0x03: case 0x05: case 0x06: case 0x0a: case 0x0f: case 0x16: return 1;
            case 0x0d: case 0x10: case 0x11: case 0x14: case 0x15: case 0x17: return 2; // 0x0d: a choice, its list after
            case 0x07: return 3;
            default: return 0;
            }
        }

        bool character(uint8_t b) { return b >= 0x20 && b <= 0x7a && b != '{' && b != '}'; }

        // A message's bytes in RAM, to its end (a zero not a code's parameter).
        std::vector<uint8_t> message(const uint8_t *ram, uint32_t at)
        {
            std::vector<uint8_t> out;
            while (at < kRam && out.size() < kLongest)
            {
                const uint8_t b = ram[at++];
                if (b == 0)
                    break;
                out.push_back(b);
                for (int n = b < 0x20 ? parameters(b) : 0; n > 0 && at < kRam; --n)
                    out.push_back(ram[at++]);
            }
            return out;
        }

        struct Key
        {
            std::string file, id;
            bool valid() const { return !file.empty(); }
        };

        // (A table read where no block is loaded yet holds anything: reads past RAM answer 0.)
        uint16_t rd16(const uint8_t *ram, uint32_t at)
        {
            if (at > kRam - 2)
                return 0;
            uint16_t v;
            std::memcpy(&v, ram + at, 2);
            return v;
        }
        uint32_t rd32(const uint8_t *ram, uint32_t at)
        {
            if (at > kRam - 4)
                return 0;
            uint32_t v;
            std::memcpy(&v, ram + at, 4);
            return v;
        }

        std::string hex4(uint32_t v)
        {
            char s[8];
            std::snprintf(s, sizeof s, "%04X", v & 0xffffu);
            return s;
        }

        uint32_t crc32(const uint8_t *p, size_t n)
        {
            uint32_t c = ~0u;
            for (size_t i = 0; i < n; ++i)
            {
                c ^= p[i];
                for (int k = 0; k < 8; ++k)
                    c = c >> 1 ^ (0xedb88320u & (0u - (c & 1u)));
            }
            return ~c;
        }

        // A table's messages: (index, start) of each. Its first offset is its size; a scene's table has more slots
        // than lines, the spare ones all at the block's end (its highest offset, held by several slots): left out.
        // `end`: the table plus its highest offset, every byte of it the block's (what a scene's name is the CRC of).
        std::vector<std::pair<uint32_t, uint32_t>> entries(const uint8_t *ram, uint32_t table, uint32_t *end = nullptr)
        {
            std::vector<std::pair<uint32_t, uint32_t>> out;
            if (table >= kRam)
                return out;
            const uint32_t count = rd16(ram, table) / 2;
            if (count == 0 || count > 0x1000)
                return out;
            uint32_t highest = 0, held = 0;
            for (uint32_t i = 0; i < count; ++i)
            {
                const uint32_t o = rd16(ram, table + 2 * i);
                if (o > highest)
                    highest = o, held = 1;
                else if (o == highest)
                    ++held;
            }
            for (uint32_t i = 0; i < count; ++i)
            {
                const uint32_t o = rd16(ram, table + 2 * i);
                if (o < highest || held == 1)
                    out.emplace_back(i, table + o);
            }
            if (end)
                *end = std::min(table + highest, kRam);
            return out;
        }

        // The scene loaded: its name ("scene/" and its CRC), worked out again when its first bytes change.
        struct Scene
        {
            uint8_t first[kFingerprint] = {};
            std::string name;
        } g_scene;
        const std::string &sceneName(const uint8_t *ram)
        {
            if (g_scene.name.empty() || std::memcmp(g_scene.first, ram + kAreaText, kFingerprint) != 0)
            {
                std::memcpy(g_scene.first, ram + kAreaText, kFingerprint);
                uint32_t end = kAreaText;
                entries(ram, kAreaText, &end);
                char name[24];
                std::snprintf(name, sizeof name, "scene/%08X", crc32(ram + kAreaText, end - kAreaText));
                g_scene.name = name;
            }
            return g_scene.name;
        }

        Key keyOf(const uint8_t *ram, uint16_t id)
        {
            const uint32_t bank = id >> 12;
            if (bank == 0)
                return {sceneName(ram), hex4(id)};
            if (bank <= 0xa)
                return {"system", hex4(id)};
            if (bank <= 0xd)
                return {"extra", hex4(id)};
            return {};
        }

        // ---- The translation shown ------------------------------------------------------------------------------
        struct Slot
        {
            uint32_t at = 0;
            std::vector<uint8_t> bytes;
        };
        std::map<std::string, std::map<std::string, Slot>> g_slots; // file -> id -> its place and bytes
        bool g_on = false;
        std::vector<bozo::text::Translation> g_all; // every translation found

        // ---- The pictures -----------------------------------------------------------------------------------------
        struct PictureFile
        {
            std::string language;
            std::vector<std::pair<uint32_t, std::vector<uint8_t>>> pictures; // the English pixels' CRC-32, the language's
        };
        std::vector<PictureFile> g_pictureFiles; // every *.pictures file found, in the folders' order
        struct Picture
        {
            uint32_t at = 0;
            const std::vector<uint8_t> *bytes = nullptr;
        };
        std::map<uint32_t, Picture> g_pictures; // the language shown's: the English picture's CRC-32 -> its copy
        std::set<uint32_t> g_pictureSizes;

        void loadPictures(const std::vector<std::filesystem::path> &folders)
        {
            for (const std::filesystem::path &folder : folders)
            {
                std::error_code ec;
                std::vector<std::filesystem::path> files;
                for (const auto &e : std::filesystem::directory_iterator(folder, ec))
                    if (e.path().extension() == ".pictures")
                        files.push_back(e.path());
                std::sort(files.begin(), files.end());
                for (const std::filesystem::path &path : files)
                {
                    std::ifstream in(path, std::ios::binary);
                    std::vector<uint8_t> b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                    if (b.size() < 20 || std::memcmp(b.data(), "BOFDQPX1", 8) != 0)
                    {
                        std::printf("[bofdq:text] %s: not a pictures file\n", path.string().c_str());
                        continue;
                    }
                    PictureFile f;
                    for (size_t i = 8; i < 16 && b[i] != 0; ++i)
                        f.language += static_cast<char>(b[i]);
                    uint32_t count, crc, size;
                    std::memcpy(&count, b.data() + 16, 4);
                    size_t at = 20;
                    for (uint32_t i = 0; i < count && at + 8 <= b.size(); ++i)
                    {
                        std::memcpy(&crc, b.data() + at, 4);
                        std::memcpy(&size, b.data() + at + 4, 4);
                        at += 8;
                        if (size > b.size() - at)
                            break;
                        f.pictures.emplace_back(crc, std::vector<uint8_t>(b.begin() + at, b.begin() + at + size));
                        at += size;
                    }
                    g_pictureFiles.push_back(std::move(f));
                }
            }
        }

        uint32_t crc32Fast(const uint8_t *p, size_t n)
        {
            static const auto table = [] {
                std::array<uint32_t, 256> t{};
                for (uint32_t i = 0; i < 256; ++i)
                {
                    uint32_t c = i;
                    for (int k = 0; k < 8; ++k)
                        c = c >> 1 ^ (0xedb88320u & (0u - (c & 1u)));
                    t[i] = c;
                }
                return t;
            }();
            uint32_t c = ~0u;
            for (size_t i = 0; i < n; ++i)
                c = table[(c ^ p[i]) & 0xffu] ^ c >> 8;
            return ~c;
        }
        std::string g_language = "en";
        std::filesystem::path g_settings; // where the chosen language is kept (none: not kept)

        // ---- The export -----------------------------------------------------------------------------------------
        std::filesystem::path g_export;
        std::map<std::string, std::map<std::string, std::string>> g_english; // file -> id -> text
        std::set<std::string> g_dumped;                                      // the blocks written whole
        std::map<std::string, std::string> g_where;                          // a scene -> the area it was first read in
        std::set<std::string> g_changed;
        int g_conflicts = 0;

        std::string jsonString(const std::string &s)
        {
            std::string out = "\"";
            for (const char c : s)
            {
                if (c == '"' || c == '\\')
                    out += '\\', out += c;
                else if (c == '\n')
                    out += "\\n";
                else
                    out += c;
            }
            return out + "\"";
        }

        void record(const std::string &file, const std::string &id, const std::string &text)
        {
            auto &messages = g_english[file];
            const auto it = messages.find(id);
            if (it == messages.end())
                messages[id] = text, g_changed.insert(file);
            else if (it->second != text && ++g_conflicts <= 20)
                std::printf("[bofdq:text] %s %s: another text than before (the block changed in the area)\n",
                            file.c_str(), id.c_str());
        }

        // A table's messages (its first offset: the table's size), each by its id.
        void dumpTable(const uint8_t *ram, uint32_t table, uint32_t firstId, const std::string &file)
        {
            for (const auto &[i, at] : entries(ram, table))
            {
                const std::vector<uint8_t> m = message(ram, at);
                record(file, hex4(firstId + i), toText(m.data(), m.size()));
            }
        }

        void dumpBlocks(const uint8_t *ram, uint16_t id, const Key &key)
        {
            const uint32_t bank = id >> 12;
            if (bank == 0 && g_dumped.insert(key.file).second)
            {
                g_where[key.file] = bofdq::cheats::areaName(rd16(ram, kArea));
                dumpTable(ram, kAreaText, 0, key.file);
            }
            else if (bank >= 1 && bank <= 0xa && g_dumped.insert("system").second)
                for (uint32_t b = 1; b <= 0xa; ++b)
                    dumpTable(ram, kCommonText + rd32(ram, kCommonText + 4 * b), b << 12, "system");
        }

        void writeExport()
        {
            for (const std::string &file : g_changed)
            {
                std::string name = file;
                std::replace(name.begin(), name.end(), '/', '_');
                std::ofstream out(g_export / ("en_" + name + ".json"), std::ios::binary | std::ios::trunc);
                out << "{\n  \"format\": \"bozo-translation-1\",\n  \"game\": \"SLUS-20499\",\n"
                    << "  \"language\": \"en\",\n"
                    << "  \"name\": \"English\",\n";
                if (const auto w = g_where.find(file); w != g_where.end())
                    out << "  \"notes\": " << jsonString("first read in " + w->second) << ",\n";
                out << "  \"files\": {\n    " << jsonString(file) << ": {\n";
                const auto &messages = g_english[file];
                size_t n = 0;
                for (const auto &[id, text] : messages)
                    out << "      " << jsonString(id) << ": " << jsonString(text)
                        << (++n < messages.size() ? ",\n" : "\n");
                out << "    }\n  }\n}\n";
            }
            g_changed.clear();
        }

        // A Latin-1 character the font draws (its byte is its cell).
        bool inFont(char32_t c) { return c == 0xa1 || c == 0xbf || (c >= 0xc0 && c <= 0xff); }

        // The nearest character the font has for one it lacks.
        const char *nearest(char32_t c)
        {
            switch (c)
            {
            case U'œ': return "oe";
            case U'Œ': return "OE";
            case U'’': case U'‘': case U'‚': return "'";
            case U'“': case U'”': case U'«': case U'»': case U'„': return "\"";
            case U'°': return "o"; // the European text's "N°1"
            case U'…': return "...";
            case U'–': case U'—': return "-";
            case U' ': case U' ': return " ";
            default: return "?";
            }
        }

        int hexDigit(char c)
        {
            if (c >= '0' && c <= '9')
                return c - '0';
            if (c >= 'a' && c <= 'f')
                return c - 'a' + 10;
            if (c >= 'A' && c <= 'F')
                return c - 'A' + 10;
            return -1;
        }
    } // namespace

    std::string toText(const uint8_t *bytes, size_t size)
    {
        std::string out;
        for (size_t i = 0; i < size;)
        {
            const uint8_t b = bytes[i];
            if (character(b))
            {
                out += static_cast<char>(b);
                ++i;
                continue;
            }
            if (b == 0x01)
            {
                out += '\n';
                ++i;
                continue;
            }
            const size_t n = 1 + (b < 0x20 ? static_cast<size_t>(parameters(b)) : 0);
            out += '{';
            for (size_t k = 0; k < n && i < size; ++k, ++i)
            {
                char h[4];
                std::snprintf(h, sizeof h, k ? " %02X" : "%02X", bytes[i]);
                out += h;
            }
            out += '}';
        }
        return out;
    }

    uint8_t widthOf(uint8_t c)
    {
        // The font's cells 0xc0-0xff in order (À Á Â Ã Ä Å Æ Ç, È É Ê Ë Ì Í Î Ï, Ð Ñ Ò Ó Ô Õ Ö ×, Ø Ù Ú Û Ü Ý Þ ß, then
        // the same in lower case, ÷ for ×): each one's plain letter, Æ and æ as wide as M and m.
        static const char kPlain[] = "AAAAAAMCEEEEIIIIDNOOOOOxOUUUUYPBaaaaaamceeeeiiiidnooooo+ouuuuypy";
        if (c == 0xa1)
            return '!';
        if (c == 0xbf)
            return '?';
        return c >= 0xc0 ? static_cast<uint8_t>(kPlain[c - 0xc0]) : 0;
    }

    std::vector<uint8_t> fromText(const std::string &text)
    {
        std::vector<uint8_t> out;
        std::u32string chars;
        if (!bozo::text::decodeUtf8(text, chars))
            chars.assign(text.begin(), text.end());
        const auto space = [](char32_t c) { return c == U' ' || c == U' ' || c == U' '; };
        for (size_t i = 0; i < chars.size(); ++i)
        {
            const char32_t c = chars[i];
            // French « text »: drawn as "text" while the font has no « », without the spaces inside.
            if (space(c) && ((i > 0 && chars[i - 1] == U'«') || (i + 1 < chars.size() && chars[i + 1] == U'»')))
                continue;
            if (c == U'\n')
                out.push_back(0x01);
            else if (c == U'{')
            {
                int high = -1;
                for (++i; i < chars.size() && chars[i] != U'}'; ++i)
                {
                    const int d = chars[i] < 0x80 ? hexDigit(static_cast<char>(chars[i])) : -1;
                    if (d < 0)
                        high = -1; // a space between bytes (or anything else) ends one
                    else if (high < 0)
                        high = d;
                    else
                        out.push_back(static_cast<uint8_t>(high << 4 | d)), high = -1;
                }
            }
            else if (c < 0x80 && character(static_cast<uint8_t>(c)))
                out.push_back(static_cast<uint8_t>(c));
            else if (inFont(c))
                out.push_back(static_cast<uint8_t>(c));
            else
                for (const char *s = nearest(c); *s; ++s)
                    out.push_back(static_cast<uint8_t>(*s));
        }
        out.push_back(0);
        out.push_back(0); // a code's parameters at the very end still read a zero after
        return out;
    }

    namespace
    {
        // The language kept in the settings file ("language = fr"; none: "").
        std::string savedLanguage(const std::filesystem::path &settings)
        {
            std::ifstream in(settings);
            std::string line;
            while (std::getline(in, line))
            {
                const size_t eq = line.find('=');
                if (eq == std::string::npos)
                    continue;
                auto trim = [](std::string s) {
                    const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
                    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
                };
                if (trim(line.substr(0, eq)) == "language")
                    return trim(line.substr(eq + 1));
            }
            return "";
        }
        void saveLanguage(const std::filesystem::path &settings, const std::string &key)
        {
            std::error_code ec;
            std::filesystem::create_directories(settings.parent_path(), ec);
            std::ofstream out(settings, std::ios::binary | std::ios::trunc);
            out << "# The game's text: en (English) or a translation's language (translations/*.json)\n"
                << "language = " << key << "\n";
        }
        // A name as the game's font draws it ("Français" as "Francais").
        std::string asShown(const std::string &name)
        {
            std::string out;
            for (const uint8_t b : fromText(name))
                if (b >= 0x20)
                    out += static_cast<char>(b);
            return out;
        }
    } // namespace

    void configure(const std::vector<std::filesystem::path> &folders, const std::string &language,
                   const std::filesystem::path &settings)
    {
        if (const char *dir = std::getenv("BOFDQ_TEXT_EXPORT"); dir && *dir)
        {
            g_export = dir;
            std::error_code ec;
            std::filesystem::create_directories(g_export, ec);
            std::printf("[bofdq:text] the game's text written to %s as it is read\n", g_export.string().c_str());
        }
        std::vector<std::string> errors;
        g_all = bozo::text::loadAll(folders, "SLUS-20499", errors);
        loadPictures(folders);
        for (const std::string &e : errors)
            std::printf("[bofdq:text] %s\n", e.c_str());
        g_settings = settings;
        std::string wanted = language;
        if (const char *env = std::getenv("BOFDQ_LANGUAGE"))
            wanted = env;
        else if (!settings.empty())
            wanted = savedLanguage(settings);
        if (!setLanguage(wanted, false))
            std::printf("[bofdq:text] no translation \"%s\" in the translation folders: the game's English\n",
                        wanted.c_str());
    }

    std::vector<Language> languages()
    {
        std::vector<Language> out{{"en", "English"}};
        for (const bozo::text::Translation &t : g_all)
            if (t.language != "en" &&
                std::none_of(out.begin(), out.end(), [&](const Language &l) { return l.key == t.language; }))
                out.push_back({t.language, asShown(t.name.empty() ? t.language : t.name)});
        return out;
    }

    std::string language() { return g_language; }

    bool setLanguage(const std::string &key, bool keep)
    {
        const std::string wanted = key.empty() ? "en" : key;
        const auto it = std::find_if(g_all.begin(), g_all.end(), [&](const auto &t) { return t.language == wanted; });
        if (wanted != "en" && it == g_all.end())
            return false;
        g_slots.clear();
        g_pictures.clear();
        g_pictureSizes.clear();
        g_on = false;
        g_language = wanted;
        if (keep && !g_settings.empty())
            saveLanguage(g_settings, wanted);
        if (it == g_all.end())
            return true; // the game's English
        // Each message its own place, in the files' and ids' order: the same place in every run (a save state made
        // with the translation holds the same text where the game's pointers are). Text the game keeps a pointer to
        // when the language changes stays as it was until the game asks for it again.
        uint32_t at = kArena;
        size_t placed = 0, left = 0;
        for (const auto &[file, messages] : it->files)
            for (const auto &[id, text] : messages)
            {
                Slot slot;
                slot.bytes = fromText(text);
                const uint32_t size = (static_cast<uint32_t>(slot.bytes.size()) + 3u) & ~3u;
                if (at + size > kArenaEnd)
                {
                    ++left;
                    continue;
                }
                slot.at = at;
                at += size;
                g_slots[file][id] = std::move(slot);
                ++placed;
            }
        g_on = placed > 0;
        std::printf("[bofdq:text] %s (%s): %zu messages, %u bytes of RAM%s\n", it->name.c_str(), it->language.c_str(),
                    placed, at - kArena, left ? (", " + std::to_string(left) + " left out: no room").c_str() : "");
        // The pictures after the messages (a later file's replacing an earlier one's), each on a 128-byte line (the
        // upload's DMA reads whole quadwords).
        std::map<uint32_t, const std::vector<uint8_t> *> chosen;
        for (const PictureFile &f : g_pictureFiles)
            if (f.language == wanted)
                for (const auto &[crc, bytes] : f.pictures)
                    chosen[crc] = &bytes;
        size_t shown = 0;
        for (const auto &[crc, bytes] : chosen)
        {
            at = (at + 0x7fu) & ~0x7fu;
            if (at + bytes->size() > kArenaEnd)
                continue;
            g_pictures[crc] = {at, bytes};
            g_pictureSizes.insert(static_cast<uint32_t>(bytes->size()));
            at += static_cast<uint32_t>(bytes->size());
            ++shown;
        }
        if (shown)
            std::printf("[bofdq:text] %zu pictures in the language, to 0x%x\n", shown, at);
        return true;
    }

    uint32_t translate(uint8_t *ram, uint16_t id, uint32_t english)
    {
        if (!g_on && g_export.empty())
            return english;
        const Key key = keyOf(ram, id);
        if (!key.valid())
            return english;
        if (!g_export.empty() && english < kRam)
        {
            dumpBlocks(ram, id, key);
            const std::vector<uint8_t> m = message(ram, english);
            record(key.file, key.id, toText(m.data(), m.size()));
            if (!g_changed.empty())
                writeExport();
        }
        if (!g_on)
            return english;
        const auto file = g_slots.find(key.file);
        if (file == g_slots.end())
            return english;
        const auto slot = file->second.find(key.id);
        if (slot == file->second.end())
            return english;
        std::memcpy(ram + slot->second.at, slot->second.bytes.data(), slot->second.bytes.size());
        return slot->second.at;
    }

    uint32_t picture(uint8_t *ram, uint32_t source, uint32_t size)
    {
        const uint32_t at = source & 0x1ffffffu;
        if (g_pictures.empty() || !g_pictureSizes.count(size) || at > kRam - size)
            return source;
        const auto it = g_pictures.find(crc32Fast(ram + at, size));
        if (it == g_pictures.end() || it->second.bytes->size() != size)
            return source;
        std::memcpy(ram + it->second.at, it->second.bytes->data(), size);
        return it->second.at;
    }
} // namespace bofdq::text
