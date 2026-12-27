# Changelog

## Unreleased

- Replaced `[AssemblyPaths]` with the target assembly's library directory and added `[CoreCLR] tpa_allowlist`; CoreCLR now uses an empty `APP_PATHS` and a minimal TPA containing allowlisted entries plus the target.
- CoreCLR assembly precedence now follows `[AssemblyPaths]` and a TPA allowlist instead of native file-open redirects. Configure the desired replacement directories in `override`.
- `target_assembly` is required in `[General]`; it no longer defaults to the ModTek preloader.
- Removed the legacy `[UnityMono]` assembly path settings and `[CoreCLR]` `platform_lib_dir`. Use `[AssemblyPaths]` rules instead.
- Removed the `BH_ASSEMBLY_SEARCH_PATHS` environment variable.
