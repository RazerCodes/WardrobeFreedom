# Wardrobe Freedom 2.0.0-rc.3 verification

- Windows x64 Release ASI SHA-256: 44F995455FA0885B033B589A76D82D2D9D4DCAC7EEDA1889A7AD78955220BE88
- Four of four CTests passed. The lifecycle test loads the compiled ASI, checks the Wardrobe Freedom plugin name, rejects the wrong ABI and title, verifies clean rollback on hook or tick failure, and checks startup and shutdown against a VISE host fixture.
- The outfit fixture verifies L3 and R3 restore only the latest set worn in the toggled region. It also checks original accessory changes and owned versus foreign layer variants.
- The original wardrobe's stock L3 action wins while available, including before the Rename label becomes visible. The added regression test fails on RC2 because initial registration never sends notifications for the three modified L3 fields. RC3 publishes those updates through the game's field notifier.
- PE inspection found two VISE exports and KERNEL32.dll as the sole static import. VISE is provided by the runner. No ASI for the legacy ViceHook implementation, dependency DLLs, saves, engine files, or other mods are shipped.
- Before the rename, the NoForcedClothes RC3 binary loaded in a private Better Larp process with the GTA VI 1.0.2.1 title and VISE 0.9.8. The game acknowledged native footer text registration and suppression of the automatic outfit fallback for the loaded player.
- This renamed binary was verified offline. End-to-end use of the original wardrobe and its controller buttons is not yet confirmed. The offline checks do not substitute for the live take-off, redress and Rename flows.
