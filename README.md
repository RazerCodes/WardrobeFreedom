# Wardrobe Freedom

Wardrobe Freedom adds upper- and lower-clothing toggles to the original GTA VI Story Mode wardrobe. It also suppresses automatic replacement of eligible pieces and preserves Lucia's stock body layers during supported accessory changes.

## License

Wardrobe Freedom is released under the [MIT License](LICENSE). Anyone can use, copy, modify, redistribute, or integrate the wardrobe system and source code into their own mods, including commercial projects. Keep the copyright and license notices with copies or substantial portions of the code. See [Third-party notices](THIRD-PARTY-NOTICES.md) for applicable notices.

## Install and use

1. Extract `WardrobeFreedom.asi` from the distribution ZIP into the runner's VISE plugin folder. Better Larp uses `%LOCALAPPDATA%\larp-more-better\bin\plugins`.
2. If updating, replace the existing `WardrobeFreedom.asi`. Use Leonida Extras by itself if you already use its integrated wardrobe features.
3. Restart the runner and open a Safehouse wardrobe. When the wardrobe shows the upper-clothing action, **L3** toggles the upper clothing. **R3** toggles the lower clothing. **A** still selects or wears the highlighted item. On pages that assign **L3** to Rename, the original action takes priority.

Press **U** to toggle upper clothing and **O** to toggle lower clothing on the keyboard. The original wardrobe footer changes its hints as you switch between keyboard and controller. With a controller it shows the game's own R3 and L3 icons. Controller buttons **L3** and **R3** still work.

## Clothes are remembered, and the wardrobe is optional

- Removed clothes are saved in `WardrobeFreedom.removed.txt` next to the ASI, separately for each character and outfit. After a restart or a character switch, the same toggle brings back exactly the pieces that were taken off. Nothing is restored if the outfit is a different one or the region is already dressed.
- On foot, **Num 7** toggles the upper clothing and **Num 9** the lower clothing without opening the wardrobe. The keys do nothing in vehicles, while a VISE menu is open or while Shift, Ctrl or Alt is held.
- On a GTA VI build other than 1.0.2.1 the mod installs no hooks. Only Num 7 and Num 9 work there, using native functions, and the game may put clothes back on by itself. This mode has not been run in-game.

The current standalone targets the GTA VI 1.0.2.1 wardrobe interfaces and VISE 0.9.8 or a compatible VISE host with ABI 1.10. Version 1.2.0 adds the memory, the number pad keys and the reduced mode described above. See [verification](VERIFICATION.md) for the tested controls and runner coverage.

## Source and release package

- [Package guide](WardrobeFreedom-README.md) contains the detailed controls, build commands and credits.
- [Verification](VERIFICATION.md) records the artifact hash and test results.
- [Third-party notices](THIRD-PARTY-NOTICES.md) records the dependencies and their licenses.
- [Standalone source](standalone/) and [tests](test/) are built with [CMake](CMakeLists.txt).

A distribution ZIP contains `WardrobeFreedom.asi`, the package guide, verification notes, MIT license and third-party notices. GitHub lists uploaded packages under [Releases](https://github.com/RazerCodes/WardrobeFreedom/releases). A GitHub-generated source ZIP contains the tracked source files and documentation. To build the ASI from source, follow the CMake commands in the package guide.

gta6repo-claim-71d6d977349ea3
