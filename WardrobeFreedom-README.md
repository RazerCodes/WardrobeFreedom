# Wardrobe Freedom 1.2.0

Standalone mod for GTA VI Story Mode on Better Larp. It uses VISE 0.9.8 or a compatible VISE host with ABI 1.10 and the same GTA VI 1.0.2.1 wardrobe interfaces. The standalone ASI includes no other mods, no game assets and no separate launcher.

## Install

Use WardrobeFreedom.asi from the 1.2.0 package. Put it in the game's **VISE plugin** directory. In Better Larp this is `%LOCALAPPDATA%\larp-more-better\bin\plugins`. Restart the game. Look for `Wardrobe Freedom: standalone outfit completion and stock wardrobe controls active` in the VISE log.

If updating, replace the existing `WardrobeFreedom.asi` in the VISE plugin directory. Use Leonida Extras by itself if you already use its integrated wardrobe features.

## Controls

In the original wardrobe, click **L3** to take off or put back upper clothing and **R3** for lower clothing. **A** still selects or wears the highlighted item. L3 is available when the wardrobe footer shows the toggle. If the game assigns L3 to Rename, use another wardrobe page to toggle upper clothing. R3 retains its separate action. With the game window focused, press **U** for upper clothing and **O** for lower clothing. The original wardrobe footer changes its hints when you switch between keyboard and controller. With a controller it shows the game's own R3 and L3 icons.

The plugin keeps the previous clothing for the current character and outfit while the game is running. It suppresses automatic completion when the player's eligible outfit is built and preserves Lucia's stock body layers during matching accessory changes. Choosing an outfit or putting on clothing explicitly can still dress the character. Lucia uses separate stock entries for upper detail, lower detail and hair. If a region is still covered or its layer is already present, the plugin does not add another layer for it.

On foot, **Num 7** (upper) and **Num 9** (lower) do the same without opening the wardrobe. Removed clothes are remembered per character and outfit in `WardrobeFreedom.removed.txt` next to the ASI, also after a restart.

## Build and verification

Use a Windows x64 MSVC toolchain and a local checkout of [VISE 0.9.8](https://github.com/letilav0/VISE/tree/v0.9.8). Set VISE_SOURCE_DIR to the path of your checkout and run these commands from the Wardrobe Freedom source directory.

~~~powershell
cmake -S . -B build -DVISE_SOURCE_DIR=C:/path/to/VISE-0.9.8
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
~~~

CMake writes the ASI to `build/Release/WardrobeFreedom.asi`.

The offline checks exercise the ASI's VISE entry points, unsupported ABI rejection, the hook-free mode on unknown game builds, hook and tick rollback, startup and teardown, layer rules, outfit changes, and the original wardrobe footer. See `VERIFICATION.md` for the private Better Larp playtest status and artifact hash.

## Credits

The standalone reuses the wardrobe action and automatic outfit completion code from SafehouseWardrobe. Third-party notices and the source of the three stock item identifiers are listed in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
