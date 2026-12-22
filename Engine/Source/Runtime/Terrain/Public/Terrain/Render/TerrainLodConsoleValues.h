#pragma once

#include <Base/Types.h>

namespace rocks {

// 지형 LOD 설정에 들어가는 콘솔 변수 값이다(Docs/Design/Terrain 3.8절·3.10.1절). 계산
// (TerrainLodSettings::Compute)이 콘솔 변수를 직접 읽지 않게 값으로 넘긴다. 기본값은 변수 기본값과
// 같다. Current()가 지금 스레드에 묶인 설정 snapshot에서 읽는다.
//
// 사용 예:
//   const TerrainLodConsoleValues console = TerrainLodConsoleValues::Current();
//   if (console != lastConsole_) { ResendAll(); }
struct TerrainLodConsoleValues {
    // terrain.override_lod0_screen_size 등이다(UE landscape.OverrideLOD0ScreenSize 등 — 0보다 클
    // 때만 모든 지형의 값을 바꾼다. 출시 빌드에서는 늘 끔이다).
    float overrideLod0ScreenSize = -1.0f;
    float overrideLod0Distribution = -1.0f;
    float overrideLodDistribution = -1.0f;
    float overrideLodBlendRange = -1.0f;
    // terrain.lod0_distribution_scale·terrain.lod_distribution_scale이다(UE
    // r.LandscapeLOD0DistributionScale·r.LandscapeLODDistributionScale — 품질별 값을 쓰는 지형에는
    // 곱하지 않는다).
    float lod0DistributionScale = 1.0f;
    float lodDistributionScale = 1.0f;
    // 묶음 quality.terrain의 수준이다(UE sg.LandscapeQuality).
    int32 quality = 3;

    ROCKS_TERRAIN_API static TerrainLodConsoleValues Current() noexcept;

    friend bool operator==(const TerrainLodConsoleValues&,
                           const TerrainLodConsoleValues&) noexcept = default;
};

} // namespace rocks
