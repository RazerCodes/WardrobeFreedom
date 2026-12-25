# Wardrobe Freedom 1.2.0 verification

- Windows x64 Release ASI SHA-256: FA4B57B72CF749D1C3966DDD5C2D41BE24DE385686189FBBFC18C255BB170B7D
- Four of four CTests passed. New checks cover the restart round trip, loading an older save, worn clothes, separate regions, another outfit slot, an unreadable outfit, switching characters, mixed old and new clothes, damaged files, changes without the wardrobe, and the hook-free mode on an unknown build.
- In-game test of this exact build on 2026-12-25: Better Larp, a private save copy, VISE and no other mods. The user confirmed that the wardrobe footer shows the game's R3 icon instead of the letters. The log records L3 and R3 each removing and restoring clothing.
- Still NOT_RUN in-game: Num 7 and Num 9, the file after a real restart and any GTA VI build other than 1.0.2.1.

## 1.1.0 verification

- Windows x64 Release ASI SHA-256: 268DF56C1A380E9C81DB7727EDE70CC601BCF3858AFA9DCF7BC40B8A27D0003B
- Version 1.1.0 changes the RC6 plugin version string only. The gameplay and UI source is identical to the RC6 in-game test.
- All four CTests passed after rebuilding 1.1.0. The renamed build has not been separately run in-game.

## RC6 verification

- Windows x64 Release ASI SHA-256: F36162B4706B121D3DDF7E5D77A4DA0B63E6BF8ECD6C0EE5DA524F44CE9F59C4
- Four of four CTests passed. The input fixture checks the U/O action mapping, modifier handling and keyboard/controller hint selection. The footer fixture verifies both captions on the original UI object and protects the stock Rename entry.
- The exact build was loaded in Better Larp with VISE 0.9.8 and a private save copy. The user confirmed that U and O worked in the original wardrobe and that the hints switched between keyboard and controller. The live log records removal and restoration for both clothing regions. Vodka and VIctory have not been retested on RC6.

## RC5 verification

- Windows x64 Release ASI SHA-256: D063524C0D2AD7DC2CF52F0406EDEF1A71BCC055E91F27A39558293EA5155367
- Four of four CTests passed. The lifecycle test loads the compiled ASI, verifies rollback and exercises a VISE host fixture.
- The outfit fixture verifies that L3 and R3 restore only the latest set worn in the toggled region and tests accessory changes and body layer ownership.
- The footer regression reproduces L3 being blocked by an enabled placeholder with an empty caption. RC5 handles the distinct active UI copy after the template is registered. It uses the managed owner passed to the native notifier. The regression fails on RC4 and passes on RC5. A pending stock Rename keeps L3 in the offline test.
- This exact build ran in Better Larp with a private save copy. L3 appeared in the original wardrobe footer and both sticks removed and restored clothing as confirmed by native outfit readback. The run did not exercise the Rename entry. Vodka and VIctory have not been retested on RC5.
- The ASI exports the two required VISE entry points. KERNEL32.dll is its sole static import. No dependency DLLs, saves, game assets or other mods are shipped.
