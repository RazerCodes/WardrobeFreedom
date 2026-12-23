# Wardrobe Freedom 2.0.0-rc.3

Standalone mod for GTA VI Story Mode on Better Larp. It uses VISE 0.9.8 or a compatible VISE host with ABI 1.10 and the same GTA VI 1.0.2.1 wardrobe interfaces. The standalone ASI includes no other mods, no game assets and no separate launcher.

## Install

Use WardrobeFreedom.asi from the 2.0.0-rc.3 package. Put it in the game's **VISE plugin** directory. In Better Larp this is `%LOCALAPPDATA%\larp-more-better\bin\plugins`. Restart the game. Look for `Wardrobe Freedom: standalone outfit completion and stock wardrobe controls active` in the VISE log.

Install only one mod that changes this wardrobe logic. When upgrading, remove the old NoForcedClothes.asi from the VISE plugins directory or the legacy ViceHook mods directory before installing WardrobeFreedom.asi. Leonida Extras already has the integrated wardrobe feature, so use the standalone with that integrated ASI absent.

## Controls

In the original wardrobe, click **L3** to take off or put back upper clothing and **R3** for lower clothing. **A** still selects or wears the highlighted item. L3 is available when the wardrobe footer shows the toggle. If the game assigns L3 to Rename, use another wardrobe page to toggle upper clothing. R3 retains its separate action.

The plugin keeps the previous clothing for the current character and outfit while the game is running. It suppresses automatic completion when the player's eligible outfit is built and preserves Lucia's stock body layers during matching accessory changes. Choosing an outfit or putting on clothing explicitly can still dress the character. Lucia uses separate stock entries for upper detail, lower detail and hair. If a region is still covered or its layer is already present, the plugin does not add another layer for it.

## Build and verification

Use a Windows x64 MSVC toolchain and a local checkout of [VISE 0.9.8](https://github.com/letilav0/VISE/tree/v0.9.8). Set a scratch directory with enough free space and run:

~~~powershell
cmake -S . -B D:/Codex-Scratch/WardrobeFreedom/build -DVISE_SOURCE_DIR=D:/path/VISE-0.9.8
cmake --build D:/Codex-Scratch/WardrobeFreedom/build --config Release
ctest --test-dir D:/Codex-Scratch/WardrobeFreedom/build -C Release --output-on-failure
~~~

The packaged ASI is built by CMake. The existing `build.cmd` and `test/run.cmd` are retained for the separate 1.x ViceHook prototype. They do not build or test the 2.x release.

The offline checks exercise the ASI's VISE entry points, unsupported ABI and game build rejection, hook and tick rollback, startup and teardown, layer rules, outfit changes, and the original wardrobe footer. See `VERIFICATION.md` for the private Better Larp playtest status and artifact hash.

## Credits

The standalone reuses the wardrobe action and automatic outfit completion code from SafehouseWardrobe. Third-party notices and the source of the three stock item identifiers are listed in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
