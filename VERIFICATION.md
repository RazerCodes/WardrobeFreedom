# Wardrobe Freedom 2.0.0-rc.5 verification

- Windows x64 Release ASI SHA-256: D063524C0D2AD7DC2CF52F0406EDEF1A71BCC055E91F27A39558293EA5155367
- Four of four CTests passed. The lifecycle test loads the compiled ASI, verifies rollback and exercises a VISE host fixture.
- The outfit fixture verifies that L3 and R3 restore only the latest set worn in the toggled region and tests accessory changes and body layer ownership.
- The footer regression reproduces L3 being blocked by an enabled placeholder with an empty caption. RC5 handles the distinct active UI copy after the template is registered. It uses the managed owner passed to the native notifier. The regression fails on RC4 and passes on RC5. A pending stock Rename keeps L3 in the offline test.
- This exact build ran in Better Larp with a private save copy. L3 appeared in the original wardrobe footer and both sticks removed and restored clothing as confirmed by native outfit readback. The run did not exercise the Rename entry. Vodka and VIctory have not been retested on RC5.
- The ASI exports the two required VISE entry points. KERNEL32.dll is its sole static import. No dependency DLLs, saves, game assets or other mods are shipped.
