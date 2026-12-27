// Translations (BozoEngine's bozo/text/translation.h files): the game's text in another language, laid over what
// Mess_adrs_get answers. The menu's override of Mess_adrs_get (bofdq_menu.cpp) calls translate() with the game's own
// answer. See docs/TRANSLATIONS.md for the files' contents.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace bofdq::text
{
    // The folders translation files are read from (in order: a later file's messages replace an earlier one's), the
    // language to show ("" or "en": the game's own English) and the file the language chosen in the game is kept in
    // (none: not kept; else its language replaces `language`). BOFDQ_LANGUAGE overrides both. Called once at start.
    void configure(const std::vector<std::filesystem::path> &folders, const std::string &language,
                   const std::filesystem::path &settings = {});

    // The languages to choose from: English, then each translation found (its name as the game's font draws it).
    struct Language
    {
        std::string key, name;
    };
    std::vector<Language> languages();
    std::string language(); // the one shown ("en": the game's English)
    // Shows `key`'s text from the next message the game asks for (keep: also in the settings file). False when there
    // is no such translation (nothing changes).
    bool setLanguage(const std::string &key, bool keep);

    // A message's address in RAM, the game's (`english`, Mess_adrs_get's answer) or its translation's. With
    // BOFDQ_TEXT_EXPORT=<folder>, the game's text is also written there as translation files (en).
    uint32_t translate(uint8_t *ram, uint16_t id, uint32_t english);

    // A picture's pixels to upload (Sce_pixel_trans: `size` bytes at `source`): the language's copy of a caption drawn
    // as a picture (the official translations' *.pictures, matched by the English pixels' CRC-32), else `source`.
    uint32_t picture(uint8_t *ram, uint32_t source, uint32_t size);

    // A page (0..3) of the ending movies' subtitles in the language shown: 512 x 256 4-bit pixels, rows in order, the low
    // half first (the official translations' *.pictures); nullptr: the game's English.
    const std::vector<uint8_t> *subtitles(uint32_t page);

    // An enemy's name (`english`, the start of its record: the enemies' at 0x116a000, the bosses' at 0x1fe1000; or a
    // battle's copy of it, 0x7cf9c0) or its translation's; any other address as it is. With BOFDQ_TEXT_EXPORT, both tables are also written.
    uint32_t enemyName(uint8_t *ram, uint32_t english);

    // The game's bytes as a translation file writes them, and back (bofdq_text.cpp: "\n", "{XX ..}" codes).
    std::string toText(const uint8_t *bytes, size_t size);
    std::vector<uint8_t> fromText(const std::string &text);

    // The font's Latin-1 letters (0xa1 and 0xbf, Spanish's opening marks; 0xc0-0xff, the accented letters, from À to
    // ÿ): the USA game never prints them and Get_font_width has no width for them (a whole cell, 16). The plain
    // character whose width one takes (É: E, ß: B), 0 for any other byte.
    uint8_t widthOf(uint8_t c);
} // namespace bofdq::text
