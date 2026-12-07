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
    // The folders translation files are read from (in order: a later file's messages replace an earlier one's) and the
    // language to show (BOFDQ_LANGUAGE overrides it; "" or "en": the game's own English). Called once at start.
    void configure(const std::vector<std::filesystem::path> &folders, const std::string &language);

    // A message's address in RAM, the game's (`english`, Mess_adrs_get's answer) or its translation's. With
    // BOFDQ_TEXT_EXPORT=<folder>, the game's text is also written there as translation files (en).
    uint32_t translate(uint8_t *ram, uint16_t id, uint32_t english);

    // The game's bytes as a translation file writes them, and back (bofdq_text.cpp: "\n", "{XX ..}" codes).
    std::string toText(const uint8_t *bytes, size_t size);
    std::vector<uint8_t> fromText(const std::string &text);
} // namespace bofdq::text
