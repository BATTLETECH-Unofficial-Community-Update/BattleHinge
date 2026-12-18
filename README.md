# BattleHinge

A minimal, clean-room LGPL-2.1 native bootstrapper built specifically for **HBS BattleTech** and **ModTek** across both **Unity Mono** (retail Unity 2018.4, UCU Unity 6) and **Unity 7 CoreCLR (.NET 10)** — without the general-purpose IL2CPP / BepInEx machinery of general Unity injectors.

## What It Supports

- **Configuration (`battlehinge_config.ini`):**
  - `[General]` `enabled`, `target_assembly` (required; no default). BattleHinge invokes the static `Doorstop.Entrypoint.Start` method in the target assembly after runtime initialization.
  - `[AssemblyPaths]` comma-separated `override` and `fallback` path lists, optionally prefixed with a Unity version. BattleHinge detects version strings such as `2018.4.2f1`, preferring versions followed by a build hash. For each mode, the most specific matching rule wins: full version > major.minor > major > unversioned. Unversioned rules also apply when no Unity version is detected. An empty value disables paths for that mode; an absent rule falls through to a less specific rule and then to no paths.
  - `[UnityMono]` `debug_enabled`, `debug_address`, `debug_suspend`
- **CoreCLR TPA:** BattleHinge filters `TRUSTED_PLATFORM_ASSEMBLIES` by an exact-basename allowlist, currently `System.Private.CoreLib.dll`, preserving matching entries in their original order and casing. Matching is case-insensitive on Windows and macOS and case-sensitive on Linux. A non-null list without a match becomes empty and is logged; an absent or null property, or an allocation failure, leaves the original unchanged and is logged. Other assemblies resolve through `APP_PATHS` and the runtime's normal probing.
- **Windows x64 (`winhttp.dll` proxy):**
  - Proxies all 92 System32 `winhttp.dll` exports with static CRT linking (`KERNEL32.dll` import only).
  - Hooks `UnityPlayer.dll`'s `GetProcAddress` IAT directly (no `GetCommandLine` hook required, so it works on retail Unity 2018, Unity 6, and Unity 7 alike).
  - **Mono path:** wraps `mono_set_assemblies_path` / `mono_set_assemblies_path_null_separated` with `[override..., game Managed, fallback...]`, configures the Mono soft debugger when `debug_enabled=true`, and invokes the entry point immediately after `mono_jit_init_version`.
  - **CoreCLR path:** orders `APP_PATHS` as `[override..., original paths..., fallback..., target_dir]`, filters TPA, and invokes the entry point via `coreclr_create_delegate`.
- **Linux x64 (`libbattlehinge.so`) & macOS Universal2 (`libbattlehinge.dylib`):**
  - Launched via [`scripts/run.sh`](scripts/run.sh) (`LD_PRELOAD` on Linux, `DYLD_INSERT_LIBRARIES` on macOS, auto-detecting native `arm64` vs Rosetta `x86_64` via `lipo -archs`).
  - Intercepts both `dlopen`/`dlsym` lookups (Linux exported `dlsym` via `dlvsym`, macOS `__DATA,__interpose`) and flat symbols for Mono (`mono_set_assemblies_path`, `mono_set_assemblies_path_null_separated`, `mono_jit_init_version`) and CoreCLR (`coreclr_initialize` `APP_PATHS` + TPA + `coreclr_create_delegate`).

## Testing & Building Locally

- **Windows (x64, Visual Studio C++ Build Tools):**
  ```powershell
  powershell -ExecutionPolicy Bypass -File tests/win_smoke.ps1
  ```
- **Linux / macOS:**
  ```sh
  make -C src/posix test
  ```
  Runs the shared C unit suite (`tests/test_core.c`) and the POSIX `LD_PRELOAD` / `DYLD_INSERT_LIBRARIES` mock-runtime preload smoke test (`tests/posix_smoke.sh`).

  ```sh
  bash tests/realruntime/run.sh
  ```
  Needs the .NET 10 SDK. Preloads the built loader into a host that starts a real runtime and checks that an `APP_PATHS` override supplies `Assembly-CSharp.dll`. Set `RUNTIME_DIR` to select the managed runtime libraries and, when separate, `CORECLR_PATH` to select the native runtime, for example Unity's `CoreCLR/lib` and `CoreCLR/native/libcoreclr.so`. On Linux, add the native runtime directory to `LD_LIBRARY_PATH` when using Unity's separate native directory. This is a synthetic host, not a Unity player test.

## Releases

- `battlehinge_all_<version>.zip` (`win-x64/winhttp.dll`, `linux-x64/libbattlehinge.so`, `macos-universal/libbattlehinge.dylib`, `run.sh`, `battlehinge_config.ini.example`, `LICENSE`, `README.md`, `SHA256SUMS.txt`)
- `SHA256SUMS.txt`

## Credits

BattleHinge's design and functionality are based on [Unity Doorstop](https://github.com/NeighTools/UnityDoorstop). Credit to [CptMoore](https://github.com/CptMoore) and the [BATTLETECH: Unofficial Community Update](https://btucu.org) team for development and maintenance of BattleHinge.

## AI Disclosure

BattleHinge was developed with the assistance of AI harnesses, including Antigravity, Claude, and Codex.

## License

LGPL-2.1 — GNU Lesser General Public License, Version 2.1. See [LICENSE](LICENSE). Matches ModTek (`LGPL-2.1`).
