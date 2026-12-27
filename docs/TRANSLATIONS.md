# Translations

The game's text can be shown in another language from translation files: UTF-8 JSON in BozoEngine's
`bozo-translation-1` format (`BozoEngine/runtime/include/bozo/text/translation.h`). The port reads them from
`translations/` beside the game (the build copies the repository's there, the player's build too) and then from
`translations/` in the user folder (`%APPDATA%\Breath_Of_Fire_Dragon_Quarter_Recomp`), a later file's messages
replacing an earlier one's.

The language is chosen in the game's Options, on the Video page's **Language** row (English, then each translation
found), and takes effect with **Apply**: from the next text the game asks for (text already on screen stays until
it is drawn again). The choice is kept in the user folder's `language.ini` (`language = fr`) and read when a played
game starts; runs with a pad script, the story bot or a hidden window show the English.
`BOFDQ_LANGUAGE=<key>` (`fr`, `it`, `es`, `de`, `en`) overrides both, in any run.

## The translations

`translations/` has the whole game in French (`fr`), Italian (`it`), Spanish (`es`) and German (`de`): every
message of the common text, the extra words and the 74 scenes (4,760 messages each; the rest are the same in every
language: names, cries, numbers). They were made from the exported English in two passes: first the names (items,
weapons, armor, shields, key items, skills, areas, status words), then the text, which uses those names as they are.
Each message was checked against the English: the same codes in the same order (a message starting with a code
starts with it too), the same number of boxes (`{02}`), no more lines a box than the English has, and no line wider
in the font than the widest English line of its kind; a dialogue box its text outgrows takes a bigger style of
the same look (below). The enemies' names are translated too, where they are not proper names.

Choices worth knowing when correcting them:

- Stats: French PV/PA/ATT/DÉF/MAG/VIT/DÉP; Italian HP/AP/ATT/DIF/MAG/VEL/MOV; Spanish HP/AP/ATQ/DEF/MAG/VEL/MOV;
  German keeps the English ones.
- Names inserted by the game (`{17 ..}`, `{05 ..}`: an item, an enemy) are the translation's own names, but their
  gender and plural are not known: sentences around them are worded to need neither where possible.
- The ants' and fairies' speech keeps the English's `z` lisp and `yoo` in each language's own way.
- Proper names stay (EndSector, BioCorp, Kokon-Horay, Telecorder, the ants' names, Origin as Elyon's title in
  Italian and German).

## The official translations (a European disc)

The European release (SLES-51496) has Capcom's own French, German, Spanish and Italian. With a copy of that disc, the
launcher's **Maintenance** tab, **Official translations**, reads them into the user folder's `translations/`
(`official_fr.json`, `official_de.json`, `official_es.json`, `official_it.json`): they replace the port's own
translations message by message, the next time the game starts. Nothing is rebuilt, so it works before or after the
game is prepared. They are the game's text: never in this repository or its downloads, only read from the player's
disc. By hand:

```
python tools/bofdq_text_import.py <the European disc's image, or its extracted folder> <user folder>/translations
```

The European disc keeps each block of text five times, in the USA's archives (an EMI entry's sector count's high half
is its language: 0x200 English, 0x300 German, 0x400 French, 0x600 Spanish, 0x700 Italian), with the USA's ids: the
same banks, the same slots. `tools/bofdq_text_scenes.json` gives each area archive's scene its name (the CRC-32 of
its English block on the USA disc). The characters are Latin-1, 0xb1 the French `œ` (the USA font has no `œ`: shown
as `oe`). A few words are as the disc has them: the Spanish camp menu's `Opcion"`, for one.

The import also brings the captions the game draws as pictures, in each language (`official_<language>.pictures`,
`tools/bofdq_text_pictures.py`): the opening's narration ("This is a tiny tale of time..", T007E000), "I'll choose
you!" (T005, T006) and Chetyre's last words (T022). The European disc lays its narration out its own way (a longer
line on two rows, an eleventh row in a second picture), so each language's lines are laid again into the USA's rows,
each where the English is drawn: a line split at a space across the two rows the program gives it, or made smaller
when wider than the program draws (German's longest lines). The port uploads the language's picture in place of the
English (`Sce_pixel_trans`), matched by the English pixels' CRC-32; the game's own pictures stay as they are.

The enemies' names come with the text. The ending movies' subtitles, pictures too, come in the same `.pictures` file: a
language's four pages take the English ones' place in video memory when the movie starts (the lines' order and times
are the same on both discs). An import made with 0.2.9 or before has neither: import again.

## Getting the English text

`python tools/bofdq_text_export.py game <folder>` writes the whole English text from the extracted disc
(`scripts/extract_iso.sh`), one file per block, ready to copy and translate (5,225 messages):

- `en_system.json`: the common text (1,683 messages): menus, items, weapons, armor, shields, key items, skills,
  abilities, battle words, the areas' names.
- `en_extra.json`: a second block's words (HP, AP, ATK, ..., 593 messages).
- `en_enemies.json`, `en_bosses.json`: the enemies' names (97 and 40).
- `en_scene_<CRC>.json`: one story scene's text (dialogue, signs; 74 scenes). Its `notes` name the areas it is
  loaded in.

`BOFDQ_TEXT_EXPORT=<folder>` writes the same files from the running game instead, as each block is read (the
scenes' `notes` then name the area each was first read in).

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
    "scene/7829C51F": { "0004": "{07 06 FF 7E}Je devais savoir..{02}si les hommes\nméritaient{02}de toucher le ciel\nà nouveau.." }
  }
}
```

Files are named after the game's blocks of text: `system`, `extra`, and `scene/` plus the CRC-32 of the scene's
block up to its table's highest offset (where its last message starts; the table's spare slots point there). A
message's key is the game's id for it in 4 hex digits. A message left out stays in English.

The enemies' names are in two more, optional, files: `enemies` (the ones met in the areas) and `bosses` (the ones of
the story's battles). A name's key is its enemy's number in the game's table, in 4 hex digits:

```json
"enemies": { "0003": "Duc", "0013": "Squelette" },
"bosses": { "0001": "Cyclope" }
```

A name left out stays in English, and a translation without these files works as before. They are shown by the
battle's notices ("Extra Turn for ..."), the enemy panel (Profile), the enemies' count and the messages that name one. The
panel is the narrowest: about 13 letters (the disc's own longest names have 14). Several enemies share a name (two
Zombies, two Duke Battlers): each has its number.

What a message holds:

- `\n`: the line's end (the game's 0x01). Lines are not wrapped: a line wider than its box runs out of it.
- Menu labels drawn in fixed slots: keep them as short as the slots. The camp menu's Command list (`B001`-`B007`:
  Item, Trap, Equip, Skill, Party, Options, Quit) holds 8 letters; past that the word runs out of the panel and its
  end is drawn twice.
- `{..}`: the game's codes in hex, a code with its parameters together. Keep them where the English has them (their
  meanings as far as seen in play, not all confirmed):
  `{07 ss xx zz}` opens a box (below), `{13}` pauses, `{02}` turns to the next box, `{06 xx}` waits, `{0F xx}`
  ends a scene line, `{03 xx}`..`{04}` colours a word, `{16 00}` is Ryu's name, `{11 xx 00}` a button's picture.
- A question: `{0D xx yy}` asks it, and the choice list follows in the same message, a box of its own and one item a
  line: `Questions?{13}{0D 01 00}{07 58 FF 69}Mission?
Where To?
..No Questions`. Translate the items too, and keep
  each one as wide as the English's longest at most: the list's box is the width its `{07}` code sets, not its text's.
  (Files exported before 0.2.1 cut these messages at `{0D}`: export again.)
- Characters: the font has space to `z` (ASCII 0x20-0x7a, without `{` `|` `}` `~`) and Latin-1's letters: `¡`, `¿`
  and every accented letter from `À` to `ÿ` (`é`, `ç`, `ñ`, `ä`, `ß`...; the USA game never prints them, the port
  gives each its plain letter's width). Others are shown as the nearest it has (`œ` as `oe`, `« text »` as `"text"`,
  `°` as `o`); anything else shows as `?`.

A box's size is not the text's: it is its style `ss`, from a table (`default_kaiwa_init`, 0x28bfe0): widths 336,
272, 208 and 144 (`ss` & 3 = 0..3) in heights 40, 30 and 20 (`ss` 0x00-0x03, 0x04-0x07, 0x08-0x0b; other families
look different). `zz` places it: 0x78 and over centred (on a 512-wide screen), under it a grid (x = 80 + 32 × (zz
mod 12)), with bit 0x80 over a character. A box holds about 0.84 of its width in the font's widths (the English: a
208 box's lines up to about 175) and 1, 2 or 3 lines (heights 20, 30, 40). A translation whose text needs more
can use a bigger style of the same family: the four translations do, where they need it and the box stays on the
screen.

## What it does not reach yet

- Words drawn as pictures: the battle's command panels (Party, COMBO, Cancel, LV1 attack), Magic / Trap, the title
  and main menu's options, the HUD's labels. The story's captions drawn as pictures and the ending movies' subtitles
  are in English unless the official translations are imported (above).
- Text the port draws itself (the Video / Cheats / Warp / Items pages and their help lines) is English only.

## How it works

`Mess_adrs_get` (0x147d20) answers every message's address from its id; the port's override (`bofdq_menu.cpp`)
gives its answer to `bofdq::text::translate` (`runtime/bofdq_text.cpp`), which hands back the translation's text
instead, each message in its own place in RAM nothing uses (0x20000-0xeffff), the same place in every run. Without
a translation nothing changes: the game's RAM and the story bot's runs stay the same.

Names are the exception: `Get_name_str2` (0x167850: an item's, a weapon's, ..., a skill's name, a level after it)
reads the common text's table itself. Its override lets the game make its copy and puts the translation's name in
its place: the battle's lists (Ryu's skills, Nina's magic, the items) showed English under every translation
before 0.2.5.

The enemies' names are the start of their records (0x116a000 + n * 0xf8, 0x1fe1000 + n * 0xf8), which stay as they
are. The three functions that show one are given the translation's instead (`bofdq::text::enemyName`): `Get_iname_str`
(0x1682b0, the `{17 ..}` code), `Str_n_copy` (0x137360, the `{05 ..}` of a battle's notices) and `Winprint_str`
(0x1375e0, the enemy panel, which prints the battle's own copy of the name: its unit has the record's number).
