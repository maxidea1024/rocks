// 지형 LOD 콘솔 변수와 품질 묶음(Docs/Design/Terrain 3.8절·3.10.1절).
#include <Base/Compiler.h>
#include <Terrain/Render/TerrainConsoleSettings.h>

#include <Config/CVar.h>
#include <Config/CVarAccess.h>
#include <Config/CVarGroup.h>
#include <Config/ConfigContext.h>
#include <Core/Error.h>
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
#endif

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
    if (auto registered = context.Register(DebugViewModeVar, SplineFalloffModulationVar);
        !registered) {
        return registered;
    }
#endif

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
#endif

} // namespace terrain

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
