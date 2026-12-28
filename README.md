# Wardrobe Freedom

Wardrobe Freedom extends the native wardrobe, Outfit wheel, vehicle wardrobe, safehouse mirror, shower and Lucia body shape in GTA VI Story Mode.

## Installation

- Requirements are Windows x64, GTA VI Story Mode 1.0.2.1, and VISE 0.9.8 or a compatible host. The native Wardrobe Freedom settings page requires VISE 1.2.0 with Native Settings Pages.
- Close the game and extract the package into the runner's VISE directory. Keep both the ASI and `plugins/WardrobeFreedom/mirror.txt` at their packaged paths.
- On upgrading, replace the previous `WardrobeFreedom.asi`. If an earlier Wardrobe Freedom build installed `scripts/mirror_tracker.luau`, disable that legacy script and keep its existing `scripts/.data/mirror_tracker.json` for import.
- Use one provider for each feature.

## Controls

| Where | What to use |
|---|---|
| Outfit wheel, Items → Outfits, on foot | L3/U for upper clothing and R3/O for lower clothing. Use the native B/Ctrl action to tie or loosen supported hairstyles. |
| Safehouse wardrobe | Use L3/U or R3/O when the clothing footer offers the actions. The game's Rename action takes priority. Supports 20 saved outfits per character by default. |
| Lucia's Underwear entry | Enable **Always without underwear** with the extra action in the original wardrobe. The option applies when highlighting and wearing the stock underwear outfit. |
| Pause → Wardrobe Freedom → Körperform → Lucia | Enable the adjustment and set Brustumfang or Brustfülle from 0 to 100. Uses VISE 1.2.0 Native Settings Pages. |
| Vehicle wardrobe | The native Add to Trunk menu supports 10 outfits by default. |
| Safehouse mirror | Reuse recorded salon or barber styles for free in the original mirror. Eligible magazine styles still use the game's unlock conditions. |
| Shower | Orbit with the mouse or right stick. Zoom with the mouse wheel or left/right on the D-pad. Use L3/U to open or finish grooming, left/right to switch variants, and R3/O to reset. |

The native Wardrobe Freedom pause page groups key layout, outfit limits, Lucia body shape and the shower camera. It uses VISE 1.2.0 Native Settings Pages. Older hosts retain the original key-layout switch. The hairstyle toggle, removed clothing and shower grooming use story-save data. Hairstyle restoration also requires the same base hairstyle. The older global removed-clothes text file from v1.2 is not imported into individual story saves. A style bought before the mirror tracker ran may need to be reacquired if the game no longer records it.

Outfit limits and the shower camera apply after a restart. The page uses the existing keys in `plugins/WardrobeFreedom.ini`:

```ini
[SavedOutfits]
Limit=20

[TrunkOutfits]
Limit=10

[Shower]
Camera=1
```

The supported limits are 10–31 wardrobe slots and 5–200 vehicle slots. Reducing the wardrobe limit can remove above-limit entries when the game next saves. Items above a reduced vehicle limit are hidden while that limit is active.

## Language and translations

Open **Pause → Wardrobe Freedom → General / Allgemein** to select a language. English and German are built in. Spanish, French, Italian, Brazilian Portuguese and Polish ship as additional language files. The selection is saved as `[General] Language` in `plugins/WardrobeFreedom.ini`. Reopen the settings page to see the translated tab names.

To add a language, copy `translation.lang.example` in `plugins/WardrobeFreedom/Translations/`, rename it to a language code such as `nl.lang`, and translate the values. Save the file as UTF-8. Restart the game and select the new language. Missing custom strings use English. The README in the translations folder describes the file format.

## Source

The source builds with Visual Studio 2022 x64, CMake 3.24 or newer, and the VISE SDK source tree (1.2.0 for the native Settings page) passed as `VISE_SOURCE_DIR`. See the [changelog](CHANGELOG.md), [release notes](RELEASE-NOTES.md), [MIT license](LICENSE) and [credits](CREDITS.md).
