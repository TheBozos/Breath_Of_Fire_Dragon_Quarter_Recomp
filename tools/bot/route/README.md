# The story route

The whole of Breath of Fire: Dragon Quarter, played by the story bot (`runtime/bofdq_bot.cpp`; its steps in
`runtime/bofdq_bot.h`), as 81 legs from the boot to the end's "CONGRATULATIONS! THANK YOU FOR YOUR PLAYING".

- `route.txt`: the legs in order, `N FROM SCRIPT TO`. A leg loads the checkpoint `FROM.state` (`-`: the boot), runs
  `SCRIPT.bot` to its end, and the script's `save` steps write `TO.state` (and a few other checkpoints) for the next.
- `<SCRIPT>.bot`: the legs. Each starts with what it covers; the comments name the areas by their ids (X0NN the
  dungeons, T0NN the towns, hex as the warp tables give them), the doors, people and spots by their coordinates.
- `run_route.sh [FIRST [LAST]]`: runs legs FIRST..LAST with the headless runner, each to its script's end
  (`BOFDQ_BOT_EXIT=1`), the checkpoints under `build/bot/states` (`BOFDQ_ROUTE_STATES`), a log per leg under its
  `logs/`. It stops at the first leg whose checkpoint is not written. `BOFDQ_ROUTE_SEED=<folder>` supplies start
  checkpoints made earlier, to run a stretch alone.

```
tools/bot/route/run_route.sh            # the whole story, from the boot
tools/bot/route/run_route.sh 41 51      # IndustTwo to Trinity HQ's first key, from checkpoints made before
```

The whole route is some 716000 game frames (3.3 hours of play); the headless runner takes about as long. It has been
replayed end to end in one chain, each leg from the checkpoint the leg before it wrote, from the boot to the credits.

## What the legs do

| Legs | Stretch |
|---|---|
| 00-08 | the boot and New Game, Ranger HQ, Zeno's briefing, the lift port, the freight tunnel, the encounters tutorial |
| 09-18 | BioCorp's lifts and its Danger Room, the Genic Processor, the lift train's fall, the Cyclops, Nina, Lin |
| 19-26 | EndSector, the station: Bosch's betrayal and the dragon's battle |
| 27-34 | the lift up to LowSector, the gas trap, the BioCorp ID from the Ranger who carries it |
| 35-43 | BioCorp Labs, the cold levels, the Storage ambush, Asimov and Zeno, the Industrial Zone, Tantra (41), MidSector |
| 44-51 | the Old Trade Sector, Trinity HQ: Mebeth's scene, the barracks' rest, Nina's ward battle, the first key (M) |
| 52-66 | Lifeline and rebuilt Bosch, TopSector, Power One, Deamoned on its roof (the D-Key), the teleporter to Centre |
| 67-76 | Centre's magic squares, Cupid (the C-Key), Yezuit (the J-Key), the Regents' conference room |
| 77-80 | the Cemetery's keys and seal, the Geovator, Elyon, Bosch, Chetyre (D-Breath), the ending and the credits |

The battles are won under the bot's cheats (HP, one-hit kills, infinite AP, the D-Counter frozen), which the legs set
at their start; the last battle turns the AP and D-Counter ones off. No leg sets a story flag or gives an item: the
story's events play as the game intends (the notes: `docs/RECOMP_NOTES.md`, "The story bot").
