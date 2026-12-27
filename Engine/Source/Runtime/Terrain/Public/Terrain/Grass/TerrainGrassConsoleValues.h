#pragma once

#include <Base/Types.h>

namespace rocks {

// grass 콘솔 변수의 값이다(Docs/Design/Terrain 6.6절·6.8.4절 — UE grass.*). 기본값은 변수의
// 기본값과 같다.
struct TerrainGrassConsoleValues {
    // terrain.grass.enable이다. 거짓이면 있는 grass도 지운다.
    bool enable = true;
    // terrain.grass.density_scale이다. grass 종류의 enableDensityScaling이 참일 때 곱한다.
    float densityScale = 1.0f;
    // terrain.grass.cull_distance_scale이다.
    float cullDistanceScale = 1.0f;
    // 그리지 않는 거리의 몇 배 안에서 만들고(guard_band_multiplier) 몇 배까지
    // 유지하는지다(guard_band_discard_multiplier).
    float guardBand = 1.3f;
    float guardBandDiscard = 1.4f;
    // 유지 거리를 벗어난 grass를 지우기까지의 시간(초)과 프레임 수다. 둘 다 지나야 지운다.
    float minTimeToKeep = 5.0f;
    int32 minFramesToKeep = 30;
    // 인스턴스 컴포넌트 하나에 넣는 최대 수다.
    int32 maxInstancesPerComponent = 65536;
    // 동시에 도는 배치 작업과 프레임마다 시작하는 작업의 수다.
    int32 maxAsyncTasks = 4;
    int32 maxCreatePerFrame = 1;
    // 참이면 제외 상자를 보지 않는다.
    bool ignoreExcludeBoxes = false;
    // 참이면 풀을 광선 추적 장면에 넣는다(UE r.RayTracing.Geometry.LandscapeGrass).
    bool rayTracing = false;
    // grass를 살피는 프레임 간격이다.
    int32 tickInterval = 1;
    // 명령 terrain.grass.flush를 부른 횟수다.
    uint32 flushSerial = 0;
    // 품질 묶음 quality.terrain의 수준이다.
    int32 quality = 3;

    // 지금 스레드에 묶인 설정 snapshot의 값이다. 콘솔 변수를 등록하지 않았으면 Fatal이다.
    // 예: const TerrainGrassConsoleValues console = TerrainGrassConsoleValues::Current();
    ROCKS_TERRAIN_API static TerrainGrassConsoleValues Current() noexcept;

    // 컴포넌트 하나의 최대 수를 장면이 담을 수 있는 수의 1/4 아래로 자른 값이다. 작은 장치에서도
    // 구역이 잘게 나뉘어 들어간다.
    // 예: console = console.LimitedTo(scene->MaxSceneInstances());
    ROCKS_TERRAIN_API TerrainGrassConsoleValues LimitedTo(uint32 maxSceneInstances) const noexcept;

    friend bool operator==(const TerrainGrassConsoleValues&,
                           const TerrainGrassConsoleValues&) noexcept = default;
};

} // namespace rocks
