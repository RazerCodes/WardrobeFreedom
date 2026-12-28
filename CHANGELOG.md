# Wardrobe Freedom changelog

## 1.3.0

- **Outfit wheel:** Under Items → Outfits, L3/U toggles upper clothing and R3/O toggles lower clothing on foot. J/K are available as an alternative keyboard layout. B/Ctrl ties or loosens supported hairstyles. The game keeps its equip action.
- **Safehouse wardrobe:** L3/R3 update the character preview on the current row. The original Rename action retains priority. Clothing controls are confined to the wardrobe and stay hidden at the mirror.
- **Outfit slots:** The wardrobe defaults to 20 slots per character and supports 10–31. The native vehicle wardrobe defaults to 10 and supports 5–200. Limits take effect after restart. Lowering the wardrobe limit can remove above-limit entries when the game next saves. Above-limit vehicle outfits are hidden while the lower limit is active.
- **Mirror:** The original safehouse mirror can reuse recorded salon or barber styles for free without changing salon prices. Purchases are tracked separately for Lucia and Jason, and eligible magazine styles retain their normal unlock conditions. Older mirror-tracker data can be imported.
- **Shower:** Orbit from the original camera position with the mouse or right stick. Zoom with the wheel or D-pad. Use L3/U to open or finish grooming, left/right to switch variants and R3/O to reset. The original camera returns on exit.
- **Story saves:** Removed clothing, supported hairstyle choices and grooming use the active story save. Hairstyle restoration requires the same base style. The saved grooming choice, including Smooth, is applied when removing lower clothing. The old global removed-clothes file from 1.2.0 is not assigned to a save automatically.
- **Lucia:** The optional underwear action applies both in the wardrobe preview and when wearing the stock outfit. The body-shape controls adjust bust size and fullness from 0 to 100 for the player and wardrobe preview. Body shape starts disabled.
- **Settings and compatibility:** The native pause page uses VISE 1.2.0 and groups controls, outfit limits, body shape and the shower camera. Older hosts retain the original key-layout switch.
- **Languages:** The native language selector offers English, German, Spanish, French, Italian, Brazilian Portuguese and Polish. The mod detects custom UTF-8 `.lang` files at startup and saves the selection by language code. Missing custom strings fall back to English.

## 1.2.0

- Remembered removed clothes across restarts and character switches in `WardrobeFreedom.removed.txt`, separately for each character and outfit. Restoring clothing requires the corresponding outfit and an undressed region.
- Added Num 7 and Num 9 for on-foot clothing toggles. These shortcuts are inactive in vehicles, in the VISE menu and while Shift, Ctrl or Alt is held.
- Displayed the original R3 icon in the wardrobe and added a fallback mode without wardrobe hooks for unsupported game builds. That fallback was not verified in-game.

## 1.1.0

- Released the standalone wardrobe controls. U/O and L3/R3 toggle upper and lower clothing. The native footer follows the input device, while the original Wear and Rename actions keep priority.
- Preserved eligible removed pieces and Lucia's original body layers during supported accessory changes.

See [verification](VERIFICATION.md) for the standalone test records.
