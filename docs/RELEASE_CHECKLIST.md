# Release checklist

1. Confirm `VERSION`, `CHANGELOG.md`, launcher version and intended `v` tag agree. `cmake/bozo_engine.json` pins a published BozoEngine release (version and SHA-256).
   Every fix the changelog credits to the engine is in that release: `gh pr list -R TheBozos/BozoEngine --search
   "head:bofdq/"` lists none still open that this release needs (BozoEngine#250 sat open four days while the notes
   said it would ship).
2. Run native regression suites and `python -I tests/test_release_tools.py`. Keep logs outside tracked source.
   Run the flicker check over the saved states (`tools/bofdq_flicker.py --baseline` the previous release's report,
   kept outside the tree): no stop may rise by more than its threshold; look at the marked picture of any that does.
3. Build through the shared bench lock. Run `tools/make_release.py --version VERSION --kit KIT --out OUT --with-sources`.
   This exports committed source and builds the static launcher with the pinned offline kit.
4. Verify the player ZIP with `--verify-zip`, verify both SHA-256 files, and inspect licences and corresponding sources.
   No executable from the game, overlay, sound module, disc archive, save or generated game source may be shipped.
5. Extract to a separate writable player installation. Run the bundled compiler check and launcher `--self-check`
   with an invalid disc. Check English/French screens and error handling. Exercise cancel/resume with the owner's disc.
6. Prepare from an unmodified SLUS-20499 disc with the bundled tools. Test Play: the Capcom logo and the opening movie,
   New Game to Ryu under control, a battle, sound, START's camp menu (its save picture), and a memory-card save at a
   save point loaded again by Continue after a restart. In the game's Options (the title's, and the camp menu's),
   L1 / R1 through every page: Video (each setting, widescreen), Cheats, Warp (a warp from the camp), Items (one
   given), Quit Game. Move the installation and recheck Play and preparation.
   Preserve the original saves and checkpoint; use isolated copies for automated runs.
7. Commit on main (or merge the PR), wait for the checks, then tag the version (`v0.1.0`) on that commit and push the tag.
   A test build first: Actions, Release, Run workflow with no tag (version `0.0.0-test.<run>`, no draft).
8. Wait for the version-tag release workflow; check the draft's player ZIP, checksum and toolchain source ZIP/checksum,
   and the Linux archive (`-linux.tar.gz`, the workflow's linux job, `make_release.py --linux`) with `--verify-zip` and
   `sha256sum -c`. On Linux (WSL or Docker is enough), extract it, prepare from the disc through
   `dragon-quarter-launcher --selftest` or `python3 source/tools/bofdq_build.py`, and play. A headless boot
   (`game/bofdq --headless --frames 6000 --dump-ram FILE`) gives the same RAM as the Windows build's.
   The AppImage (`-x86_64.AppImage`, from the same job: BozoEngine's `tools/appimage`, of the release
   `tools/appimage.json` names) on a system without a compiler: it unpacks, prepares from the disc and plays; `--play`; a
   newer one updates the folder and keeps the game. Its `-sources.tar` goes on the same release (GCC and glibc are GPL
   and LGPL).
   Publish after the player checks pass. Download the published artifacts, verify hashes and install outside the checkout.
9. Confirm installed launcher `--version`, `source/release.ini`, game `built_from.ini` and release version agree.
   Record checked routes and remaining acceptance limits; do not claim a full story playthrough from smoke tests.
