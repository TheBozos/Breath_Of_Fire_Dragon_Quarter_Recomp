# Translations (prototype)

The game's text can be shown in another language from translation files: UTF-8 JSON in BozoEngine's
`bozo-translation-1` format (`BozoEngine/runtime/include/bozo/text/translation.h`). The port reads them from
`translations/` beside the game and then from `translations/` in the user folder
(`%APPDATA%\Breath_Of_Fire_Dragon_Quarter_Recomp`), a later file's messages replacing an earlier one's. For now the
language is chosen with `BOFDQ_LANGUAGE=<key>` (`fr`, ...; unset or `en`: the game's English); a row in the game's
Options is still to come.

## Getting the English text

`BOFDQ_TEXT_EXPORT=<folder>` writes the game's text there as it is read, one file per block, ready to copy and
translate:

- `en_system.json`: the common text (about 1,700 messages): menus, items, weapons, armor, shields, key items,
  skills, abilities, battle words, the areas' names. Written whole the first time any of it is read.
- `en_scene_<CRC>.json`: one story scene's text (dialogue, signs), written whole when the scene is first read. Its
  `notes` say the area it was first read in. Play (or let the story bot play) through the game to get every scene.
- `en_extra.json`: a few words of a second block (HP, AP, ATK, ...), message by message.

## A file

```json
{
  "format": "bozo-translation-1",
  "game": "SLUS-20499",
  "language": "fr",
  "name": "Français",
  "base": "en",
  "author": "...",
  "files": {
    "system": { "9004": "Objet", "9009": "Fuir" },
    "scene/CF421E71": { "0004": "{07 06 FF 7E}Je devais savoir..{02}si les hommes\nméritaient{02}de toucher le ciel\nà nouveau.." }
  }
}
```

Files are named after the game's blocks of text: `system`, `extra`, and `scene/` plus the CRC-32 of the scene's
text as the disc has it. A message's key is the game's id for it in 4 hex digits. A message left out stays in
English.

What a message holds:

- `\n`: the line's end (the game's 0x01). A box is narrow: keep the English line lengths, or shorter.
- `{..}`: the game's codes in hex, a code with its parameters together. Keep them where the English has them (their
  meanings as far as seen in play, not all confirmed):
  `{07 xx xx xx}` opens a speaker's box, `{13}` pauses, `{02}` turns to the next box, `{06 xx}` waits, `{0F xx}`
  ends a scene line, `{03 xx}`..`{04}` colours a word, `{16 00}` is Ryu's name, `{11 xx 00}` a button's picture.
- Characters: the font has space to `z` (ASCII 0x20-0x7a, without `{` `|` `}` `~`). Accented letters are shown as
  the nearest it has (`é` as `e`, `ç` as `c`, `œ` as `oe`, `«` `»` as `"`) until the font gains them; anything else
  shows as `?`.

## What it does not reach yet

- Words drawn as pictures: the battle's command panels (Party, COMBO, Cancel, LV1 attack), Magic / Trap, the title
  and main menu's options, the HUD's labels.
- The same word under several ids (a skill's name in the menu and in the battle's list): each id is its own message.
- Text the port draws itself (the Video / Cheats / Warp / Items pages and their help lines) is English only.

## How it works

`Mess_adrs_get` (0x147d20) answers every message's address from its id; the port's override (`bofdq_menu.cpp`)
gives its answer to `bofdq::text::translate` (`runtime/bofdq_text.cpp`), which hands back the translation's text
instead, each message in its own place in RAM nothing uses (0x20000-0xeffff), the same place in every run. Without
a translation nothing changes: the game's RAM and the story bot's runs stay the same.
