# injector.cpp

Minimal CreateRemoteThread + LoadLibraryW injector for cs2_esp.dll.

## Build
Add the contents of `CMakeLists-snippet.txt` to the end of the cs2-esp
repo's `CMakeLists.txt`, then build as usual. `injector.exe` lands in
`build/bin/<Config>/` next to `cs2_esp.dll`.

To get it out of CI too, add to the upload-artifact step's `path:`:
```
build/bin/Release/injector.exe
```

## Use
1. Launch CS2 with Steam launch option `-insecure -allow_third_party_software`.
   Trusted Mode (on by default) blocks all foreign-code injection, no matter
   how the injector is written; this flag is what turns that off.
2. Run `injector.exe` as Administrator, from the folder containing
   `cs2_esp.dll`.
   - No arguments: looks for `cs2.exe`, injects `cs2_esp.dll` from its own folder.
   - `injector.exe cs2.exe cs2_esp.dll 30`: waits up to 30 seconds for `cs2.exe`
     to appear, for launching the injector before the game.
3. Watch DebugView (Sysinternals) for `[cs2-esp]` lines to confirm the DLL
   actually ran and whether its own offset-range check passed.

## What changed from the first version
- Prints which step failed (OpenProcess / VirtualAllocEx / WriteProcessMemory /
  CreateRemoteThread) and decodes the common error codes, in particular
  ACCESS_DENIED, which is what Trusted Mode produces.
- Warns at start if the injector itself isn't elevated.
- Optional wait-for-process loop (third argument) instead of only working if
  the game is already running.
- Times out after 10 seconds on the remote thread instead of blocking forever
  if the DLL's init hangs.

## Still true regardless of this tool
- VAC-secure servers: don't connect while anything is injected. `-insecure`
  stops VAC but also blocks VAC-secure matchmaking; this is for offline/bot
  testing, not ranked play.
- Not compiled here (no MSVC/Windows SDK in this environment) — first build
  errors go to you to report back.
- Whether Trusted Mode's current implementation still permits this exact
  LoadLibraryW method even with the launch option is not something I can
  confirm without a live test; Valve has said they keep changing the
  countermeasures.
