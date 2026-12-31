// 지형 LOD·grass 콘솔 변수와 품질 묶음(Docs/Design/Terrain 3.8절·3.10.1절·6.6절).
#include <Base/Compiler.h>
#include <Terrain/Render/TerrainConsoleSettings.h>

#include <Config/CVar.h>
#include <Config/CVarAccess.h>
#include <Config/CVarCommand.h>
#include <Config/CVarGroup.h>
#include <Config/ConfigContext.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/Grass/TerrainGrassConsoleValues.h>
#include <Terrain/Grass/TerrainGrassLayout.h>
#include <Terrain/Render/TerrainLodConsoleValues.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
// 콘솔에 쓰는 보기 모드 이름이다. 1은 UE처럼 없다.
constexpr Span<const cvar::EnumEntry> CVarEnumNames(TerrainViewMode) noexcept {
    static constexpr cvar::EnumEntry Entries[] = {
        {"Normal", static_cast<int32>(TerrainViewMode::Normal)},
        {"LayerDebug", static_cast<int32>(TerrainViewMode::LayerDebug)},
        {"LayerDensity", static_cast<int32>(TerrainViewMode::LayerDensity)},
        {"LayerUsage", static_cast<int32>(TerrainViewMode::LayerUsage)},
        {"Lod", static_cast<int32>(TerrainViewMode::Lod)},
        {"WireframeOnTop", static_cast<int32>(TerrainViewMode::WireframeOnTop)},
        {"LayerContribution", static_cast<int32>(TerrainViewMode::LayerContribution)},
    };
    return Entries;
}
#endif

namespace terrain_console_detail {

constexpr float TerrainOverrideOff = -1.0f;
constexpr float TerrainOverrideMax = 100.0f;
constexpr float TerrainScaleMin = 0.01f;
constexpr float TerrainScaleMax = 100.0f;
constexpr int32 TerrainDefaultQuality = 3;
constexpr float GrassScaleMax = 100.0f;
constexpr float GrassMinGuardBand = 1.0f;
constexpr float GrassMaxGuardBand = 10.0f;
constexpr float GrassMaxKeepSeconds = 3600.0f;
constexpr int32 GrassMaxKeepFrames = 1000000;
constexpr int32 GrassMaxInstances = 1048576;
constexpr int32 GrassMaxJobs = 64;
constexpr int32 GrassMaxTickInterval = 1000;
#if ROCKS_WITH_EDITOR_DATA
// 콘솔에 친 값의 태그다(Config의 ConsoleInput). 같은 태그라 메뉴와 콘솔이 서로 바꾼다.
constexpr StringView TerrainConsoleTag = "console";
#endif

constinit cvar::CVar<float> OverrideLod0ScreenSizeVar =
    cvar::Var("terrain.override_lod0_screen_size", TerrainOverrideOff)
        .Help("When > 0, overrides the LOD 0 screen size of every terrain.")
        .Range(TerrainOverrideOff, TerrainOverrideMax)
        .Cheat();

constinit cvar::CVar<float> OverrideLod0DistributionVar =
    cvar::Var("terrain.override_lod0_distribution", TerrainOverrideOff)
        .Help("When > 0, overrides the LOD 0 distribution of every terrain and ignores "
              "terrain.lod0_distribution_scale.")
        .Range(TerrainOverrideOff, TerrainOverrideMax)
        .Cheat();

constinit cvar::CVar<float> OverrideLodDistributionVar =
    cvar::Var("terrain.override_lod_distribution", TerrainOverrideOff)
        .Help("When > 0, overrides the distribution of the other LODs of every terrain and "
              "ignores terrain.lod_distribution_scale.")
        .Range(TerrainOverrideOff, TerrainOverrideMax)
        .Cheat();

constinit cvar::CVar<float> OverrideLodBlendRangeVar =
    cvar::Var("terrain.override_lod_blend_range", TerrainOverrideOff)
        .Help("When > 0, overrides the LOD blend range of every terrain.")
        .Range(TerrainOverrideOff, 1.0f)
        .Cheat();

constinit cvar::CVar<float> Lod0DistributionScaleVar =
    cvar::Var("terrain.lod0_distribution_scale", 1.0f)
        .Help("Multiplier of the terrain LOD 0 distribution. Terrains with scalable LOD settings "
              "ignore it.")
        .Range(TerrainScaleMin, TerrainScaleMax);

constinit cvar::CVar<float> LodDistributionScaleVar =
    cvar::Var("terrain.lod_distribution_scale", 1.0f)
        .Help("Multiplier of the terrain distribution of the other LODs. Terrains with scalable "
              "LOD settings ignore it.")
        .Range(TerrainScaleMin, TerrainScaleMax);

#if ROCKS_WITH_EDITOR_DATA
constinit cvar::CVar<TerrainViewMode> DebugViewModeVar =
    cvar::Var("terrain.debug_view_mode", TerrainViewMode::Normal)
        .Help("How the editor viewports show terrains. LayerDebug and LayerContribution only show "
              "in the terrain edit mode.")
        .Cheat();

constinit cvar::CVar<bool> SplineFalloffModulationVar =
    cvar::Var("terrain.spline_falloff_modulation", true)
        .Help("Whether terrain splines modulate the falloff of painted layers with the texture of "
              "the layer info.");

constinit cvar::CVar<int32> GrassMapMaxRenderingVar =
    cvar::Var("terrain.grass.map.max_rendering", 3)
        .Help("Terrain components whose grass maps the editor may render at the same time.")
        .Range(1, GrassMaxJobs);

// terrain.grass.map.rebuild를 부른 횟수다. 규칙은 아래 GrassFlushSerial과 같다.
constinit uint32 GrassMapRebuildSerial = 0;

Result<void> RebuildGrassMaps(cvar::CommandContext&) noexcept {
    ++GrassMapRebuildSerial;
    return Result<void>::Success();
}

constinit cvar::ConsoleCommand GrassMapRebuildCommand =
    cvar::Command<&RebuildGrassMaps>("terrain.grass.map.rebuild")
        .Help("Builds the grass map of every terrain component of the open level again, also those "
              "that are up to date. Use it after changing a texture that a terrain material reads");

// 패치 명령을 부른 횟수다. 규칙은 GrassMapRebuildSerial과 같다.
constinit uint32 FixPatchBindingsSerial = 0;
constinit uint32 ForgetMissingPatchesSerial = 0;

Result<void> FixPatchBindings(cvar::CommandContext&) noexcept {
    ++FixPatchBindingsSerial;
    return Result<void>::Success();
}

Result<void> ForgetMissingPatches(cvar::CommandContext&) noexcept {
    ++ForgetMissingPatchesSerial;
    return Result<void>::Success();
}

// 규칙은 위와 같다.
constinit uint32 UpdateBrushesSerial = 0;

Result<void> UpdateBrushes(cvar::CommandContext&) noexcept {
    ++UpdateBrushesSerial;
    return Result<void>::Success();
}

constinit cvar::ConsoleCommand UpdateBrushesCommand =
    cvar::Command<&UpdateBrushes>("terrain.update_brushes")
        .Help("Runs every terrain script brush of the open level again, also those that are up to "
              "date or failed. Use it after changing a material or a texture that a brush reads");

constinit cvar::ConsoleCommand FixPatchBindingsCommand =
    cvar::Command<&FixPatchBindings>("terrain.fix_patch_bindings")
        .Help("Assigns every terrain patch of the open level that is not assigned correctly to a "
              "terrain and a patch edit layer. Can be undone");

constinit cvar::ConsoleCommand ForgetMissingPatchesCommand =
    cvar::Command<&ForgetMissingPatches>("terrain.forget_missing_patches")
        .Help("Forgets the terrain patches of levels that are not loaded, so that the terrain can "
              "be cooked without them. Use it when such a level was deleted. The patches are "
              "applied again if the level is loaded later. Cannot be undone");
#endif

constinit cvar::CVar<bool> GrassEnableVar =
    cvar::Var("terrain.grass.enable", true).Help("Whether terrains have grass.");

constinit cvar::CVar<float> GrassDensityScaleVar =
    cvar::Var("terrain.grass.density_scale", 1.0f)
        .Help("Multiplier of the density of every grass type that allows density scaling.")
        .Range(0.0f, GrassScaleMax);

constinit cvar::CVar<float> GrassCullDistanceScaleVar =
    cvar::Var("terrain.grass.cull_distance_scale", 1.0f)
        .Help("Multiplier of the cull distances of every grass type.")
        .Range(0.0f, GrassScaleMax);

constinit cvar::CVar<float> GrassGuardBandVar =
    cvar::Var("terrain.grass.guard_band_multiplier", 1.3f)
        .Help("Grass is created within this multiple of its end cull distance.")
        .Range(GrassMinGuardBand, GrassMaxGuardBand);

constinit cvar::CVar<float> GrassGuardBandDiscardVar =
    cvar::Var("terrain.grass.guard_band_discard_multiplier", 1.4f)
        .Help("Grass is kept within this multiple of its end cull distance.")
        .Range(GrassMinGuardBand, GrassMaxGuardBand);

constinit cvar::CVar<float> GrassMinTimeToKeepVar =
    cvar::Var("terrain.grass.min_time_to_keep", 5.0f)
        .Help("Seconds that grass is kept after it leaves the discard distance.")
        .Range(0.0f, GrassMaxKeepSeconds);

constinit cvar::CVar<int32> GrassMinFramesToKeepVar =
    cvar::Var("terrain.grass.min_frames_to_keep", 30)
        .Help("Frames that grass is kept after it leaves the discard distance.")
        .Range(0, GrassMaxKeepFrames);

constinit cvar::CVar<int32> GrassMaxInstancesVar =
    cvar::Var("terrain.grass.max_instances_per_component", 65536)
        .Help("Denser grass is split into several instanced components.")
        .Range(TerrainGrassLayout::MinInstancesPerSection, GrassMaxInstances);

constinit cvar::CVar<int32> GrassMaxAsyncTasksVar =
    cvar::Var("terrain.grass.max_async_tasks", 4)
        .Help("Grass placement tasks that may run at the same time.")
        .Range(1, GrassMaxJobs);

constinit cvar::CVar<int32> GrassMaxCreatePerFrameVar =
    cvar::Var("terrain.grass.max_create_per_frame", 1)
        .Help("Grass placement tasks that may start in one frame.")
        .Range(1, GrassMaxJobs);

constinit cvar::CVar<bool> GrassIgnoreExcludeBoxesVar =
    cvar::Var("terrain.grass.ignore_exclude_boxes", false)
        .Help("Whether grass is also placed inside exclusion boxes.");

constinit cvar::CVar<bool> GrassRayTracingVar =
    cvar::Var("terrain.grass.ray_tracing", false)
        .Help("Whether grass is visible in ray tracing effects and in path tracing (UE "
              "r.RayTracing.Geometry.LandscapeGrass).");

constinit cvar::CVar<int32> GrassTickIntervalVar =
    cvar::Var("terrain.grass.tick_interval", 1)
        .Help("Grass is updated once in this many frames.")
        .Range(1, GrassMaxTickInterval);

// terrain.grass.flush를 부른 횟수다. 명령은 설정 Sync 안에서, 읽기는 World의 Tick에서 하고 둘 다
// 게임 스레드다. World마다 마지막으로 본 값과 견주므로 어느 World인지 알 필요가 없다.
constinit uint32 GrassFlushSerial = 0;

Result<void> FlushGrass(cvar::CommandContext&) noexcept {
    ++GrassFlushSerial;
    return Result<void>::Success();
}

constinit cvar::ConsoleCommand GrassFlushCommand =
    cvar::Command<&FlushGrass>("terrain.grass.flush")
        .Help("Removes the grass of every terrain and creates it again");

// 품질 묶음이다(UE sg.LandscapeQuality). 수준이 콘솔 변수를 바꾸지는 않는다(UE
// BaseScalability.ini에도 LandscapeQuality 절이 없다) — 품질별 LOD 값을 쓰는 지형이 수준을 읽는다.
constinit cvar::CVarGroup TerrainQualityGroup =
    cvar::Group("quality.terrain", TerrainDefaultQuality)
        .Help("Terrain scalability")
        .Level(0)
        .Level(1)
        .Level(2)
        .Level(3)
        .Level(4);

} // namespace terrain_console_detail

namespace terrain {

Result<void> RegisterTerrainConsoleSettings(config::ConfigContext& context) noexcept {
    using namespace terrain_console_detail;
    if (auto region = context.RegisterConsoleRegion("terrain");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

#if ROCKS_WITH_EDITOR_DATA
    if (auto registered =
            context.Register(DebugViewModeVar, SplineFalloffModulationVar, GrassMapMaxRenderingVar,
                             GrassMapRebuildCommand, FixPatchBindingsCommand,
                             ForgetMissingPatchesCommand, UpdateBrushesCommand);
        !registered) {
        return registered;
    }
#endif

    if (auto registered =
            context.Register(GrassEnableVar, GrassDensityScaleVar, GrassCullDistanceScaleVar,
                             GrassGuardBandVar, GrassGuardBandDiscardVar, GrassMinTimeToKeepVar,
                             GrassMinFramesToKeepVar, GrassMaxInstancesVar, GrassMaxAsyncTasksVar,
                             GrassMaxCreatePerFrameVar, GrassIgnoreExcludeBoxesVar,
                             GrassRayTracingVar, GrassTickIntervalVar, GrassFlushCommand);
        !registered) {
        return registered;
    }

    return context.Register(OverrideLod0ScreenSizeVar, OverrideLod0DistributionVar,
                            OverrideLodDistributionVar, OverrideLodBlendRangeVar,
                            Lod0DistributionScaleVar, LodDistributionScaleVar, TerrainQualityGroup);
}

#if ROCKS_WITH_EDITOR_DATA
TerrainViewMode ConsoleViewMode() noexcept {
    return terrain_console_detail::DebugViewModeVar.Get();
}

Result<void> SetConsoleViewMode(TerrainViewMode mode) noexcept {
    return terrain_console_detail::DebugViewModeVar.Set(
        mode,
        {.layer = config::ConfigLayer::Console, .tag = terrain_console_detail::TerrainConsoleTag});
}

cvar::Watcher<TerrainViewMode> WatchConsoleViewMode() noexcept {
    return cvar::Watcher<TerrainViewMode>(terrain_console_detail::DebugViewModeVar);
}

bool ConsoleSplineFalloffModulation() noexcept {
    return terrain_console_detail::SplineFalloffModulationVar.GetOrDefault();
}

int32 ConsoleGrassMapMaxRendering() noexcept {
    return terrain_console_detail::GrassMapMaxRenderingVar.GetOrDefault();
}

uint32 ConsoleGrassMapRebuildSerial() noexcept {
    return terrain_console_detail::GrassMapRebuildSerial;
}

uint32 ConsoleFixPatchBindingsSerial() noexcept {
    return terrain_console_detail::FixPatchBindingsSerial;
}

uint32 ConsoleForgetMissingPatchesSerial() noexcept {
    return terrain_console_detail::ForgetMissingPatchesSerial;
}

uint32 ConsoleUpdateBrushesSerial() noexcept {
    return terrain_console_detail::UpdateBrushesSerial;
}
#endif

} // namespace terrain

TerrainGrassConsoleValues TerrainGrassConsoleValues::Current() noexcept {
    using namespace terrain_console_detail;
    TerrainGrassConsoleValues values;
    values.enable = GrassEnableVar.Get();
    values.densityScale = GrassDensityScaleVar.Get();
    values.cullDistanceScale = GrassCullDistanceScaleVar.Get();
    values.guardBand = GrassGuardBandVar.Get();
    values.guardBandDiscard = GrassGuardBandDiscardVar.Get();
    values.minTimeToKeep = GrassMinTimeToKeepVar.Get();
    values.minFramesToKeep = GrassMinFramesToKeepVar.Get();
    values.maxInstancesPerComponent = GrassMaxInstancesVar.Get();
    values.maxAsyncTasks = GrassMaxAsyncTasksVar.Get();
    values.maxCreatePerFrame = GrassMaxCreatePerFrameVar.Get();
    values.ignoreExcludeBoxes = GrassIgnoreExcludeBoxesVar.Get();
    values.rayTracing = GrassRayTracingVar.Get();
    values.tickInterval = GrassTickIntervalVar.Get();
    values.flushSerial = GrassFlushSerial;
    values.quality = TerrainQualityGroup.Get();
    return values;
}

TerrainGrassConsoleValues
TerrainGrassConsoleValues::LimitedTo(uint32 maxSceneInstances) const noexcept {
    // 장면 하나를 컴포넌트 하나가 다 차지하지 않게 한다.
    constexpr uint32 SceneShare = 4;
    const uint32 limit = math::Max(maxSceneInstances / SceneShare, 1u);
    TerrainGrassConsoleValues limited = *this;
    if (limited.maxInstancesPerComponent > 0 &&
        static_cast<uint32>(limited.maxInstancesPerComponent) > limit) {
        limited.maxInstancesPerComponent = static_cast<int32>(limit);
    }

    return limited;
}

TerrainLodConsoleValues TerrainLodConsoleValues::Current() noexcept {
    using namespace terrain_console_detail;
    TerrainLodConsoleValues values;
    values.overrideLod0ScreenSize = OverrideLod0ScreenSizeVar.Get();
    values.overrideLod0Distribution = OverrideLod0DistributionVar.Get();
    values.overrideLodDistribution = OverrideLodDistributionVar.Get();
    values.overrideLodBlendRange = OverrideLodBlendRangeVar.Get();
    values.lod0DistributionScale = Lod0DistributionScaleVar.Get();
    values.lodDistributionScale = LodDistributionScaleVar.Get();
    values.quality = TerrainQualityGroup.Get();
    return values;
}

} // namespace rocks
