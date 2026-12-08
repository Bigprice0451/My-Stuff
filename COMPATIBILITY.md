# Executable compatibility and Photo Studio placement

Photo Studio and Chloe Equipment Visibility identify the running game through its complete on-disk SHA-256. Each component also validates the game structures it uses. The file hash identifies a specific executable layout. It cannot establish whether a player owns the game.

For the standard Lost Legacy executable, the supported SHA-256 is `d6aeafb1ad7ec428cc0b4849fd45b0dfb1349e00142b7911d63b407aa4c1a73a`. On the author's machine, Steam's local manifest for depot `1659422`, manifest `9007195248264946670`, identifies the matching 60,851,480-byte file by SHA-1 `92a61e6570de3b0190c84d9cf4113a63ceec8bf9`. The manifest belongs to the installation targeting Steam build 11603225.

## When the panel reports an error

The Photo Studio panel and ReShade.log show the reason. The gear add-on also writes UnchartedChloeGear.log. For a file access error, allow a store update to finish and restart the game. For an unfamiliar digest, use the storefront's verification function. If the error persists, share the storefront, build number, executable filename and full error message. A verified file with a different loaded gear function produces its own diagnostic.

The game can start `tll-l.exe` on older CPUs. It is a separate executable with different native code. The current native profiles cover `tll.exe` and, for Photo Studio image controls, `u4.exe`. The public report did not include the affected executable or storefront. [Naughty Dog's fallback executable notes](https://feedback.naughtydog.com/hc/en-us/articles/10864555831316-UNCHARTED-Legacy-of-Thieves-PC-Version-1-3-20812-Release-Notes)

## Maintenance

The shared file verifier is in `UnchartedPhotoModeFix/src/supported_game.hpp`. It handles extended local and network paths, retries a brief sharing conflict, distinguishes an I/O or crypto failure from a completed hash comparison, and retains the result for the loaded module's lifetime. Supporting another build requires a retail reference and validation of each supported subsystem for its layout.

From `UnchartedPhotoModeFix`, run this test with the installed toolchain and a writable scratch directory. To test long paths, use the path of the known retail file through a directory junction whose total path exceeds 260 characters.

```powershell
& x86_64-w64-mingw32-clang++ -std=c++20 -O2 -static -municode tests/supported_game_tests.cpp -lbcrypt -o build/supported_game_tests.exe
& ./build/supported_game_tests.exe 'D:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection\tll.exe' 'D:\Codex Temporary'
```

## Queen's Ruby Bracelet

The bracelet adds an owned eleven-joint cloth rig. The game's first nine joints follow the wrist and arm, and its last two are simulated. An earlier version rejected the whole move when it saw an unfamiliar owned rig. The registry in `src/cloth_pose_mapping.generated.hpp` now identifies the retail bracelet. Character movement, cloth settling and cancellation all use the registry's size. The independent hair and necklace editing controls keep their original three editable rigs.

The regression in `tests/native_cloth_seek_tests.cpp` equips the bracelet with the other three rigs, exercises the Position transaction, checks the native simulated tail, requires all equipped rigs to acknowledge their resets, then unequips the bracelet and repeats the transaction. `tests/cloth_pose_followers_tests.cpp` checks the follower transforms. To verify in the game, enter Photo Mode with the bracelet equipped, translate and rotate Chloe using Position, resume, unequip it, then repeat on the same save.
