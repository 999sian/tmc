#include "assets_extractor_api.hpp"

#include <assets_extractor.hpp>
#include "port_asset_pipeline.hpp"
#include "port_asset_log.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <system_error>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace AssetExtractorApi {

namespace {

struct RomFingerprint {
    uint64_t size = 0;
    int64_t mtime = 0;
    std::string hash;
};

static std::string Fnv1aHex(const uint8_t* data, std::size_t size) {
    uint64_t h = 14695981039346656037ULL;
    for (std::size_t i = 0; i < size; ++i) {
        h ^= data[i];
        h *= 1099511628211ULL;
    }
    char out[17];
    std::snprintf(out, sizeof(out), "%016llx", static_cast<unsigned long long>(h));
    return std::string(out);
}

static std::string Fnv1aFileHex(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    uint64_t h = 14695981039346656037ULL;
    char buf[65536];
    while (in) {
        in.read(buf, sizeof(buf));
        const std::streamsize n = in.gcount();
        for (std::streamsize i = 0; i < n; ++i) {
            h ^= static_cast<uint8_t>(buf[i]);
            h *= 1099511628211ULL;
        }
    }
    char out[17];
    std::snprintf(out, sizeof(out), "%016llx", static_cast<unsigned long long>(h));
    return std::string(out);
}

RomFingerprint ComputeRomFingerprint(const std::filesystem::path& rom_path) {
    RomFingerprint fp;
    std::error_code ec;
    fp.size = std::filesystem::file_size(rom_path, ec);
    if (ec) {
        fp.size = 0;
    }
    auto t = std::filesystem::last_write_time(rom_path, ec);
    if (!ec) {
        fp.mtime = static_cast<int64_t>(t.time_since_epoch().count());
    }
    if (fp.size > 0) {
        fp.hash = Fnv1aFileHex(rom_path);
    }
    return fp;
}

bool RuntimeAssetsUpToDateImpl(const std::filesystem::path& runtime_root, const RomFingerprint& fp, bool pack_runtime) {
    const std::filesystem::path state_path = runtime_root / ".asset_build_state.json";
    if (!std::filesystem::exists(state_path)) {
        return false;
    }
    std::ifstream in(state_path);
    if (!in) {
        return false;
    }
    try {
        nlohmann::json state;
        in >> state;
        /* Extractor schema version. A stamp without the field (older
         * binary) or with a different value (extractor output changed)
         * is stale: upgrading the binary must not keep consuming caches
         * extracted by an incompatible pipeline. */
        if (!state.contains("builder_version") || !state["builder_version"].is_number_integer() ||
            state["builder_version"].get<int>() != PortAssetPipeline::kBuildStateVersion) {
            return false;
        }
        if (!state.contains("rom_size") || !state.contains("rom_mtime")) {
            return false;
        }
        if (state["rom_size"].get<uint64_t>() != fp.size) {
            return false;
        }
        /* mtime is a tiebreaker for "same-size, different ROM" (e.g.
         * a USA/EU swap that happens to land on identical sizes).
         * The buffer-only fingerprint path has no meaningful mtime
         * and stamps 0; treat 0 on either side as "no opinion" so
         * crossing between the path-based and buffer-based code
         * paths doesn't spuriously invalidate a valid runtime tree. */
        const std::int64_t state_mtime = state["rom_mtime"].get<int64_t>();
        if (fp.mtime != 0 && state_mtime != 0 && state_mtime != fp.mtime) {
            return false;
        }
        const std::string state_hash = state.value("rom_hash", std::string());
        if (!fp.hash.empty() && !state_hash.empty() && fp.hash != state_hash) {
            return false;
        }
        const std::string desired = pack_runtime ? "v1" : "loose";
        const std::string recorded = state.value("pack_format", std::string("loose"));
        if (desired != recorded) {
            return false;
        }
        return true;
    } catch (...) { return false; }
}

void StampRomFingerprint(const std::filesystem::path& runtime_root, const RomFingerprint& fp, bool pack_runtime) {
    const std::filesystem::path state_path = runtime_root / ".asset_build_state.json";
    nlohmann::json state;
    if (std::filesystem::exists(state_path)) {
        std::ifstream in(state_path);
        if (in) {
            try {
                in >> state;
            } catch (...) { state = nlohmann::json::object(); }
        }
    }
    if (!state.is_object()) {
        state = nlohmann::json::object();
    }
    state["builder_version"] = PortAssetPipeline::kBuildStateVersion;
    state["rom_size"] = fp.size;
    state["rom_mtime"] = fp.mtime;
    if (!fp.hash.empty()) {
        state["rom_hash"] = fp.hash;
    }
    state["pack_format"] = pack_runtime ? "v1" : "loose";

    PortAssetLog::EnsureDir(runtime_root);
    std::ofstream out(state_path);
    if (out) {
        out << state.dump();
    }
}

/* Wipe stale outputs so a mode switch (loose <-> pak) doesn't leave
 * orphan files in runtime_root. baserom.gba and the build-state file
 * are preserved so callers don't accidentally nuke the user's ROM. */
void WipeStaleRuntime(const std::filesystem::path& runtime_root, bool pack_runtime) {
    std::error_code ec;
    if (pack_runtime) {
        for (const auto& entry : std::filesystem::directory_iterator(runtime_root, ec)) {
            const auto& name = entry.path().filename().string();
            if (name == ".asset_build_state.json" || name == "baserom.gba") {
                continue;
            }
            if (entry.is_directory(ec)) {
                std::filesystem::remove_all(entry.path(), ec);
            } else if (entry.path().extension() == ".pak") {
                std::filesystem::remove(entry.path(), ec);
            }
        }
    } else {
        for (const auto& entry : std::filesystem::directory_iterator(runtime_root, ec)) {
            if (!entry.is_regular_file(ec))
                continue;
            if (entry.path().extension() == ".pak") {
                std::filesystem::remove(entry.path(), ec);
            }
        }
    }
}

} // namespace

std::filesystem::path DeletingPathFor(const std::filesystem::path& editable_root) {
    std::filesystem::path trash = editable_root;
    trash += ".deleting";
    return trash;
}

std::filesystem::path FindExecutableDirectory(const std::filesystem::path& argv0) {
    /* Prefer the OS-provided "where am I" mechanism over argv[0]: under some
     * launchers (most notably AppImage-wrapped IDE terminals) argv[0] and
     * the inherited cwd both point at the launcher's working directory
     * rather than the directory containing the binary, which makes a naive
     * absolute(argv[0]).parent_path() write the assets tree miles away
     * from the binary. /proc/self/exe (Linux) and GetModuleFileName
     * (Windows) always resolve to the actual binary on disk, regardless
     * of how it was invoked. */
#ifdef _WIN32
    wchar_t buf[MAX_PATH];
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::filesystem::path self(buf);
        return self.parent_path();
    }
#else
    std::error_code ec;
    std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec && !self.empty()) {
        return self.parent_path();
    }
#endif

    if (argv0.empty()) {
        return {};
    }

    std::error_code ec2;
    std::filesystem::path absolute_path = std::filesystem::absolute(argv0, ec2);
    if (ec2) {
        absolute_path = argv0;
    }

    if (std::filesystem::is_directory(absolute_path, ec2)) {
        return absolute_path;
    }

    return absolute_path.parent_path();
}

bool RuntimeUpToDate(const std::filesystem::path& runtime_root, const std::filesystem::path& rom_path,
                     bool pack_runtime) {
    const RomFingerprint fp = ComputeRomFingerprint(rom_path);
    if (fp.size == 0) {
        return false;
    }
    return RuntimeAssetsUpToDateImpl(runtime_root, fp, pack_runtime);
}

bool RuntimeUpToDate(const std::filesystem::path& runtime_root, std::uint64_t rom_size, std::int64_t rom_mtime,
                     bool pack_runtime) {
    if (rom_size == 0) {
        return false;
    }
    RomFingerprint fp;
    fp.size = rom_size;
    fp.mtime = rom_mtime;
    return RuntimeAssetsUpToDateImpl(runtime_root, fp, pack_runtime);
}

bool ExtractAssets(const Options& opt, std::string* error) {
    auto fail = [&](std::string msg) {
        if (error)
            *error = std::move(msg);
        return false;
    };

    if (opt.editable_root.empty() || opt.runtime_root.empty()) {
        return fail("editable_root and runtime_root must be set");
    }

    auto& reporter = PortAssetLog::Reporter::Instance();
    reporter.SetVerbose(opt.verbose);

    /* Compute fingerprint from rom_path when the file actually
     * exists on disk; otherwise fall back to rom_buffer so the
     * engine path (which sets rom_path = exe_dir/baserom.gba even
     * when Port_LoadRom resolved the ROM via a different candidate
     * like ../../baserom.gba) still records a non-zero size. A
     * stamped fingerprint of size=0 caused the warm-launch
     * RuntimeUpToDate check to fail on every subsequent run, which
     * triggered a wipe + re-extract loop (and visibly "broken"
     * assets if anything interrupted the wipe). */
    RomFingerprint rom_fp;
    if (!opt.rom_path.empty()) {
        std::error_code path_ec;
        if (std::filesystem::exists(opt.rom_path, path_ec)) {
            rom_fp = ComputeRomFingerprint(opt.rom_path);
        }
    }
    if (rom_fp.size == 0 && !opt.rom_buffer.empty()) {
        rom_fp.size = opt.rom_buffer.size();
        rom_fp.mtime = 0;
        rom_fp.hash = Fnv1aHex(opt.rom_buffer.data(), opt.rom_buffer.size());
    }

    if (!opt.force && rom_fp.size > 0 && RuntimeAssetsUpToDateImpl(opt.runtime_root, rom_fp, opt.pack_runtime)) {
        reporter.Finish("assets are up to date");
        return true;
    }

    if (!opt.rom_buffer.empty()) {
        if (!load_rom_from_buffer(opt.rom_buffer)) {
            return fail("failed to copy ROM buffer");
        }
    } else {
        if (opt.rom_path.empty()) {
            return fail("either rom_path or rom_buffer must be provided");
        }
        if (!load_rom(opt.rom_path)) {
            return fail(fmt::format("failed to load ROM from {}", opt.rom_path.string()));
        }
    }
    /* Do NOT touch the C globals (gRomData / gRomSize) here. In the
     * in-process path (tmc_pc) Port_LoadRom has already populated
     * gRomData with its own malloc'd 16 MB buffer and resolved every
     * ROM-derived pointer table (gUnk_08109248[], gSpriteAnimations_322[],
     * gSpritePtrs[].animations, gGlobalGfxAndPalettes, ...) against
     * THAT pointer. Reassigning gRomData to point at our `Rom` view
     * silently invalidates those tables and produces the
     * "[TEXT] UnpackTextNibbles: src=... outside ROM" + sprite-anim
     * stalls reported during the asset-pipeline-rewrite branch.
     *
     * `Rom` is a std::span (see assets_extractor.hpp). When called
     * via load_rom_from_buffer (the engine path) it aliases the
     * engine's gRomData allocation directly, so extract_bytes(...) and
     * the engine's gRomData are looking at the same backing memory
     * with no second allocation.
     *
     * The standalone asset_extractor binary mirrors Rom into gRomData
     * itself in assets_extractor_main.cpp after this call returns. */

    if (!std::filesystem::exists(opt.editable_root)) {
        std::filesystem::create_directories(opt.editable_root);
    }
    if (!std::filesystem::exists(opt.runtime_root)) {
        std::filesystem::create_directories(opt.runtime_root);
    }

    const auto t0 = std::chrono::steady_clock::now();

    /*
     * Region-aware table offsets. The engine path extracts from the ROM that
     * was actually loaded (USA/EU/JP), so every ROM-table offset below must
     * match THAT region. These were previously hardcoded to USA, so loading a
     * JP (or EU) ROM read its area/gfx/text tables at USA offsets, producing
     * garbage/empty area_tile_sets/area_room_maps/area_tables. The empty area
     * data then left gAreaTileSets[area] (etc.) dangling at runtime -> garbled
     * tiles/palettes (or a heap-use-after-free in ReadAreaSubTableEntry) on the
     * non-baseline region. Offsets are the retail-map-verified values, i.e. the
     * same addresses as kRomOffsets_{USA,EU,JP} in port/port_rom.c.
     */
    char gameCode[5] = { 0 };
    if (opt.rom_buffer.size() >= 0xB0) {
        std::memcpy(gameCode, opt.rom_buffer.data() + 0xAC, 4);
    } else if (!opt.rom_path.empty()) {
        std::ifstream rf(opt.rom_path, std::ios::binary);
        if (rf) {
            rf.seekg(0xAC);
            rf.read(gameCode, 4);
        }
    }

    Config config;
    config.gfxGroupsTableLength = 133;
    config.paletteGroupsTableLength = 208;
    config.spritePtrsCount = 329;
    config.language = 1;
    if (std::memcmp(gameCode, "BZMP", 4) == 0) { /* EU */
        config.gfxGroupsTableOffset = 0x100204;
        config.paletteGroupsTableOffset = 0x0FED88;
        /* EU's table really has 207 entries — [207] reads past the end
         * (0x8731F680, not a ROM pointer; verified against baserom_eu).
         * port_rom.c's 207 is correct; 208 made the two paths disagree
         * about a garbage trailing entry. */
        config.paletteGroupsTableLength = 207;
        config.globalGfxAndPalettesOffset = 0x5A23D0;
        config.mapDataOffset = 0x323FEC;
        config.areaRoomHeadersTableOffset = 0x11D95C;
        config.areaTileSetsTableOffset = 0x101BC8;
        config.areaRoomMapsTableOffset = 0x1070E4;
        config.areaTableTableOffset = 0x0D4828;
        config.areaTilesTableOffset = 0x1027F8;
        config.spritePtrsTableOffset = 0x002A5C;
        config.translationsTableOffset = 0x108968;
        config.variant = "EU";
    } else if (std::memcmp(gameCode, "BZMJ", 4) == 0) { /* JP */
        config.gfxGroupsTableOffset = 0x100770;
        config.paletteGroupsTableOffset = 0x0FF500;
        config.globalGfxAndPalettesOffset = 0x5A2B20;
        config.mapDataOffset = 0x324710;
        config.areaRoomHeadersTableOffset = 0x11DED8;
        config.areaTileSetsTableOffset = 0x102134;
        config.areaRoomMapsTableOffset = 0x107650;
        config.areaTableTableOffset = 0x0D4E9C;
        config.areaTilesTableOffset = 0x102D64;
        config.spritePtrsTableOffset = 0x0029B4;
        config.translationsTableOffset = 0x108ED8;
        config.variant = "JP";
    } else { /* USA (BZME) and unknown fallback */
        config.gfxGroupsTableOffset = 0x100AA8;
        config.paletteGroupsTableOffset = 0x0FF850;
        config.globalGfxAndPalettesOffset = 0x5A2E80;
        config.mapDataOffset = 0x324AE4;
        config.areaRoomHeadersTableOffset = 0x11E214;
        config.areaTileSetsTableOffset = 0x10246C;
        config.areaRoomMapsTableOffset = 0x107988;
        config.areaTableTableOffset = 0x0D50FC;
        config.areaTilesTableOffset = 0x10309C;
        config.spritePtrsTableOffset = 0x0029B4;
        config.translationsTableOffset = 0x109214;
        config.variant = "USA";
    }
    std::fprintf(stderr, "[extract] region=%s (game code %.4s) areaTileSets=0x%X\n", config.variant.c_str(), gameCode,
                 config.areaTileSetsTableOffset);
    config.outputRoot = opt.editable_root;
    config.runtimeOutputRoot = opt.runtime_root;

    auto tmark = std::chrono::steady_clock::now();
    auto tlog = [&](const char* what) {
        if (std::getenv("TMC_EXTRACT_TIMING")) {
            const auto now = std::chrono::steady_clock::now();
            std::fprintf(stderr, "[extract-timing] %s: %lld ms\n", what,
                         static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(now - tmark).count()));
            tmark = now;
        }
    };
    tlog("setup");
    WipeStaleRuntime(opt.runtime_root, opt.pack_runtime);
    tlog("wipe stale runtime");

    PakBuilderArray pak_builders;
    if (opt.pack_runtime) {
        config.packRuntime = true;
        config.pakBuilders = &pak_builders;
    }

    extract_assets(config);
    tlog("extract_assets");

    /* Drain BackgroundWriter so all aggregate JSON writes are flushed
     * before we record the build state or hand off to BuildRuntimeAssets. */
    try {
        PortAssetLog::BackgroundWriter::Instance().Wait();
    } catch (const std::exception& e) { return fail(fmt::format("background JSON writer failed: {}", e.what())); }
    tlog("background writer drain");

    if (opt.pack_runtime) {
        const auto& names = pak_category_names();
        std::vector<std::string> pak_errors(kPakCategoryCount);
        reporter.BeginPhase("paks", kPakCategoryCount);
        PortAssetLog::ParallelFor<std::size_t>(0, kPakCategoryCount, [&](std::size_t i) {
            if (pak_builders[i].Size() == 0) {
                reporter.Tick();
                return;
            }
            const std::filesystem::path out = opt.runtime_root / names[i];
            std::string err;
            if (!pak_builders[i].Write(out, &err)) {
                pak_errors[i] = std::move(err);
            }
            reporter.Tick();
        });
        reporter.EndPhase();
        for (std::size_t i = 0; i < kPakCategoryCount; ++i) {
            if (!pak_errors[i].empty()) {
                return fail(fmt::format("pak write failed ({}): {}", names[i], pak_errors[i]));
            }
        }
        if (opt.phase_done)
            opt.phase_done("paks");
    }

    std::string build_error;
    if (config.runtimeOutputRoot.empty()) {
        if (!PortAssetPipeline::BuildRuntimeAssets(opt.editable_root, opt.runtime_root, &build_error)) {
            return fail(fmt::format("failed to build runtime assets: {}", build_error));
        }
    } else if (!PortAssetPipeline::WriteBuildStateFile(opt.editable_root, opt.runtime_root, &build_error,
                                                        /*listSources=*/!opt.runtime_only)) {
        return fail(fmt::format("failed to write build state: {}", build_error));
    }

    tlog("paks + build state");
    StampRomFingerprint(opt.runtime_root, rom_fp, opt.pack_runtime);

    std::error_code rename_ec{ std::make_error_code(std::errc::operation_not_permitted) };
    if (opt.runtime_only && opt.background_cleanup) {
        /* Rename is instant and nothing looks for "<region>.deleting", so the
         * game can start while a background thread deletes the ~24k files.
         * A leftover from a run that exited mid-delete is removed by
         * Port_EnsureAssetsReadyWithDisplay on the next launch. */
        const std::filesystem::path trash = DeletingPathFor(opt.editable_root);
        std::filesystem::remove_all(trash, rename_ec);
        std::filesystem::rename(opt.editable_root, trash, rename_ec);
        if (!rename_ec) {
            std::thread([trash]() {
                std::error_code ec;
                std::filesystem::remove_all(trash, ec);
            }).detach();
            tlog("move editable tree aside (runtime_only, deleted in background)");
        }
    }
    if (opt.runtime_only && rename_ec) {
        /* ~24k files: delete them in parallel, then the now-empty directories.
         * Finished before we return, so nothing ever sees a half-deleted tree. */
        std::vector<std::filesystem::path> files;
        std::error_code ec;
        // Like remove_all, never traverse a symlink supplied as the root.
        if (!std::filesystem::is_symlink(std::filesystem::symlink_status(opt.editable_root, ec))) {
            for (auto it = std::filesystem::recursive_directory_iterator(opt.editable_root, ec);
                 !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
                if (it->is_regular_file(ec)) {
                    files.push_back(it->path());
                }
            }
        }
        PortAssetLog::ParallelFor<std::size_t>(0, files.size(), [&](std::size_t i) {
            std::error_code rm_ec;
            std::filesystem::remove(files[i], rm_ec);
        });
        std::filesystem::remove_all(opt.editable_root, ec);
        tlog("remove editable tree (runtime_only)");
    }

    const auto t1 = std::chrono::steady_clock::now();
    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
    reporter.Finish(fmt::format("asset extraction complete in {}ms", elapsed_ms));

    return true;
}

std::span<const uint8_t> LoadedRomBytes() {
    return Rom;
}

} // namespace AssetExtractorApi
