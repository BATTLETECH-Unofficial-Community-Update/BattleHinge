# BattleHinge

A minimal, clean-room LGPL-2.1 native bootstrapper built specifically for **HBS BattleTech** and **ModTek** across both **Unity Mono** (retail Unity 2018.4, UCU Unity 6) and **Unity 7 CoreCLR (.NET 10)** — without the general-purpose IL2CPP / BepInEx machinery of general Unity injectors.

## What It Supports

- **Configuration (`battlehinge_config.ini`):**
  - `[General]` `enabled`, `target_assembly` (defaults to `Mods/ModTek/lib/ModTek.Preloader.dll`)
  - `[AssemblyPaths]` comma-separated `override` and `fallback` path lists, optionally prefixed with a Unity version. BattleHinge detects version strings such as `2018.4.2f1`, preferring versions followed by a build hash. For each mode, the most specific matching rule wins: full version > major.minor > major > unversioned. Unversioned rules also apply when no Unity version is detected. An empty value disables paths for that mode; an absent rule falls back to legacy `[UnityMono]`/`[CoreCLR]` settings.
  - `[UnityMono]` `debug_enabled`, `debug_address`, `debug_suspend` (plus legacy `dll_search_path_override`, `dll_search_path_fallback`)
  - `[CoreCLR]` legacy `platform_lib_dir` (defaults to `coreclr10`, falling back to `net10` if present)
- **ModTek handoff (`BH_ASSEMBLY_SEARCH_PATHS`):**
  - Before invoking `Doorstop.Entrypoint.Start`, BattleHinge exports `BH_ASSEMBLY_SEARCH_PATHS` containing the ordered game-relative search directories (`override...`, Unity's original paths such as `Managed/`, then `fallback...`), separated by `;` on Windows and `:` on Linux/macOS.
- **Windows x64 (`winhttp.dll` proxy):**
  - Proxies all 92 System32 `winhttp.dll` exports with static CRT linking (`KERNEL32.dll` import only).
  - Hooks `UnityPlayer.dll`'s `GetProcAddress` IAT directly (no `GetCommandLine` hook required, so it works on retail Unity 2018, Unity 6, and Unity 7 alike).
  - **Mono path:** wraps `mono_set_assemblies_path` / `mono_set_assemblies_path_null_separated` with `[override..., game Managed, fallback...]`, configures the Mono soft debugger when `debug_enabled=true`, and invokes `Doorstop.Entrypoint.Start` immediately after `mono_jit_init_version`.
  - **CoreCLR path:** orders `APP_PATHS` as `[override..., game Managed, fallback..., target_dir]`, rewrites non-BCL `Managed\<Name>.dll` TPA entries from `override` left-to-right, invokes `Doorstop.Entrypoint.Start` via `coreclr_create_delegate`, and redirects `coreclr.dll`'s `CreateFileW` and `LoadLibraryExW` opens from existing non-BCL `Managed\<Name>.dll` to `Mods\.modtek\AssembliesShimmed|Injected` (and `Mods\ModTek\AssembliesOverride`).
- **Linux x64 (`libbattlehinge.so`) & macOS Universal2 (`libbattlehinge.dylib`):**
  - Launched via [`scripts/run.sh`](scripts/run.sh) (`LD_PRELOAD` on Linux, `DYLD_INSERT_LIBRARIES` on macOS, auto-detecting native `arm64` vs Rosetta `x86_64` via `lipo -archs`).
  - Intercepts both `dlopen`/`dlsym` lookups (Linux exported `dlsym` via `dlvsym`, macOS `__DATA,__interpose`) and flat symbols for Mono (`mono_set_assemblies_path`, `mono_set_assemblies_path_null_separated`, `mono_jit_init_version`) and CoreCLR (`coreclr_initialize` `APP_PATHS` + TPA + `coreclr_create_delegate`).
  - Redirects the CoreCLR library's own read-only opens (`open`/`open64` on Linux, `open`/`open$NOCANCEL` on macOS) of existing non-BCL `Managed/<Name>.dll` to `Mods/.modtek/AssembliesShimmed|Injected` (and `Mods/ModTek/AssembliesOverride`), including those made while `Doorstop.Entrypoint.Start` runs. Opens from any other library, managed file reads included, are left alone.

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
  Needs the .NET 10 SDK. Preloads the built loader into a host that starts a real runtime and checks that the rewritten `Assembly-CSharp.dll` is the one loaded.

## Releases

- `battlehinge_all_<version>.zip` (`win-x64/winhttp.dll`, `linux-x64/libbattlehinge.so`, `macos-universal/libbattlehinge.dylib`, `run.sh`, `battlehinge_config.ini.example`, `LICENSE`, `README.md`, `SHA256SUMS.txt`)
- `SHA256SUMS.txt`

## Credits

BattleHinge's design and functionality are based on [Unity Doorstop](https://github.com/NeighTools/UnityDoorstop). Credit to [CptMoore](https://github.com/CptMoore) and the [BATTLETECH: Unofficial Community Update](https://btucu.org) team for development and maintenance of BattleHinge.

## AI Disclosure

BattleHinge was developed with the assistance of AI harnesses, including Antigravity, Claude, and Codex.

## License

LGPL-2.1 — GNU Lesser General Public License, Version 2.1. See [LICENSE](LICENSE). Matches ModTek (`LGPL-2.1`).
