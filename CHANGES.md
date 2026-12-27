# Changelog

## Unreleased

- Removed `[AssemblyPaths]`; the target assembly's directory is now the single bootstrap lib directory.
- Added `[CoreCLR] tpa_allowlist`; CoreCLR now uses an empty `APP_PATHS` and a minimal TPA containing allowlisted entries plus the target.

## 0.5.0

- CoreCLR assembly precedence now follows `[AssemblyPaths]` and a TPA allowlist instead of native file-open redirects. Configure the desired replacement directories in `override`.
- `target_assembly` is required in `[General]`; it no longer defaults to the ModTek preloader.
- Removed the legacy `[UnityMono]` assembly path settings and `[CoreCLR]` `platform_lib_dir`. Use `[AssemblyPaths]` rules instead.
- Removed the `BH_ASSEMBLY_SEARCH_PATHS` environment variable.
