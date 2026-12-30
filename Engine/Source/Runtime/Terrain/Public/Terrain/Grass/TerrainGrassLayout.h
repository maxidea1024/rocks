#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// component 하나에 variety 하나를 놓는 격자의 나눔이다(Docs/Design/Terrain 6.8.3절 1–2).
// component를 sectionsPerSide² 구역으로 나누고, 구역마다 한 변 candidatesPerSide개의 자리를 둔다.
// 구역 하나가 인스턴스 컴포넌트 하나다. 실제로 놓이는 수는 weight에 따라 이보다 적다.
//
// 사용 예:
//   const auto layout = TerrainGrassLayout::Make(Vec2d(6300.0, 6300.0), 400.0f, 65536);
//   // 한 변 126개, 구역 1개
struct ROCKS_TERRAIN_API TerrainGrassLayout {
    // 구역당 최대 수의 최솟값이다(UE Max(1024, …)).
    static constexpr int32 MinInstancesPerSection = 1024;
    // 한 변 구역 수의 최댓값이다(UE MaxSqrtSubsections와 같다).
    static constexpr int32 MaxSectionsPerSide = 16;

    int32 sectionsPerSide = 1;
    // 구역 한 변의 자리 수다. 0이면 놓을 것이 없다.
    int32 candidatesPerSide = 0;
    // 구역을 가장 잘게 나눠도 구역당 최대 수를 넘어 밀도를 낮췄다. UE는 넘긴 채 만든다.
    bool densityReduced = false;

    bool IsEmpty() const noexcept {
        return candidatesPerSide <= 0;
    }

    int32 SectionCount() const noexcept {
        return sectionsPerSide * sectionsPerSide;
    }

    // 구역 하나의 자리 수다(Halton 번호가 구역마다 나아가는 수).
    uint32 SectionCandidates() const noexcept {
        return static_cast<uint32>(candidatesPerSide) * static_cast<uint32>(candidatesPerSide);
    }

    // componentSize는 component 두 변의 길이(cm, 지형 scale을 곱한 값 — 부호는 보지 않는다),
    // density는 배율까지 곱한 10 m × 10 m당 수, maxInstances는 구역당 최대 수다(1024보다 작으면
    // 1024). 크기나 밀도가 0이거나 유한하지 않으면 빈 나눔이다.
    static TerrainGrassLayout Make(const Vec2d& componentSize, float density,
                                   int32 maxInstances) noexcept;
};

} // namespace rocks
