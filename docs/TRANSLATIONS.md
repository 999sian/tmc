# Fan Translations & ROM Soft-Patching

Project Picori supports fan-translated and patched *The Legend of Zelda: The Minish Cap* ROMs without modifying your original retail dump.

## Quick Start

1. Keep your clean retail ROM (for example `baserom.gba` for USA) next to `tmc_pc`.
2. Choose one of the three workflows below:
   - **Drop-in `patches/` folder (recommended):** Place a patch file inside `patches/` (or `translations/`) next to `tmc_pc`, then select it under **Translation / Patch** on the launcher screen or in `F8 → General / ROM`.
   - **Sidecar auto-patch:** Place a patch right next to your ROM sharing the same basename (e.g. `baserom.ips`, `baserom.bps`, `baserom.ups`, or `baserom.delta` next to `baserom.gba`). It is applied automatically in memory when **Translation / Patch** is set to `Auto`.
   - **Pre-patched `.gba` / `.zip` ROM:** Pick or drop an already-patched 16–32 MiB `.gba` (or `.zip` containing one). Project Picori detects it as patched automatically and bypasses vanilla USA asset-cache overrides so translated text, fonts, title screens, and location banners always load straight from the ROM.

### CLI & Environment Override
```sh
# Load a specific patch (relative to cwd, executable dir, patches/, or translations/)
./tmc_pc --patch=Patch.delta

# Disable auto sidecar patching for this launch
./tmc_pc --patch=none

# Equivalent environment variable
TMC_ROM_PATCH=/path/to/translation.bps ./tmc_pc
```

The selected patch is persisted to `config.json` as `"rom_patch"` (`""` = auto sidecar, `"none"` = disabled, or a patch filename/path).

## Supported Patch Formats

| Format | Extensions | Notes |
|---|---|---|
| IPS / IPS32 | `.ips` | Standard hunks, RLE hunks, expansion up to 32 MiB, optional truncation |
| BPS | `.bps` | Full CRC32 verification (patch, source, target) |
| UPS | `.ups` | Full CRC32 verification (patch, source, target) |
| VCDIFF / xdelta3 | `.xdelta`, `.xdelta3`, `.delta`, `.vcdiff` | Uncompressed RFC 3284 with per-window Adler-32 verification (including `Patch.delta` from Zelda64rus) |

> **Note:** Secondary-compressed xdelta3 patches (`-S djw`/`-S fgk`/`-S lzma`) are rejected with a clear message; re-encode with `xdelta3 -S none` or apply them to a `.gba` file first.

## Notable Fan Translation Packs

| Language / Pack | Base ROM | Format | Compatibility |
|---|---|---|---|
| **Russian (Zelda64rus v1.0 / v0.999)** | USA (`BZME`) | `Patch.delta` (VCDIFF) | **Supported directly.** Drop `Patch.delta` into `patches/` with retail USA `baserom.gba` (no Windows `PATCH.bat` required), or load a pre-patched `.gba`. Data-only patch (zero ARM code edits). |
| **Portuguese — Brazil (PT-BR v1.0)** | USA (`BZME`) | `.ups` / `.ips` | **Supported.** Drop the `.ups` or `.ips` patch into `patches/` with retail USA `baserom.gba`, or load a pre-patched `.gba`. |
| **Arabic (7akeem0)** | USA (`BZME`) | `.bps` | **Supported.** Drop the `.bps` into `patches/` with retail USA `baserom.gba`. Data-only patch. Right-to-left text, outlined letters and Arabic name entry are described in [`RTL-TEXT.md`](RTL-TEXT.md). |
| **USA Multi-Language** | USA (`BZME`) | `.bps` / `.ips` / `.gba` | **Supported.** Distinct FR/DE/ES/IT pointers in the USA translation table are auto-detected and unlocked in the **Language** dropdown. |
| **Polish, Vietnamese, Turkish, Ukrainian, etc.** | USA (`BZME`) or EU (`BZMP`) | `.ips` / `.bps` / `.ups` / `.xdelta` / `.gba` | **Supported** for data-only patches (repointed text tables, fonts, graphics). |
| **Chinese / Korean (CJK)** | JP (`BZMJ`) or USA (`BZME`) | various | JP-based translations using TMC's built-in 2-byte glyph banks work natively. USA-based translations that inject custom ARM7TDMI text-renderer code cannot execute their ARM hooks natively (Project Picori logs a warning when a patch alters `0x000200..0x0B0000`). |

## Right-to-Left Languages

Text in Arabic, Hebrew and similar scripts is supported for patches that carry their own letters. See [`RTL-TEXT.md`](RTL-TEXT.md) for the data a patch has to provide.

## Asset Overrides & `mods/`

- When a patched or soft-patched ROM is loaded, Project Picori **skips** extracting `assets/` and **bypasses** all `assets/usa/` runtime overrides (palettes, graphics, sprites, animations, area tables, and text) so an existing retail USA cache on disk never overwrites translated assets.
- For Tier-1 loose file overrides (e.g. button-prompt icons), see [`mods/README.md`](../mods/README.md).

## RetroAchievements

RetroAchievements only recognizes unmodified retail No-Intro ROM hashes. Because soft-patching leaves your `baserom.gba` untouched on disk, simply set **Translation / Patch** to `None (unpatched)` (or pass `--patch=none`) to switch back to a verified retail run anytime.
