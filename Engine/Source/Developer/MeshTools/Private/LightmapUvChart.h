#pragma once

#include "LightmapUvLayout.h"

// 라이트맵 UV 생성의 chart 단계 공용 부분이다(UE FMeshChart·FChartFinder — LayoutUV.cpp).
namespace rocks::mesh_build {

// 같은 UV 판정 임계값이다(UE 판 2 이상 NEW_UVS_ARE_SAME = THRESH_POINTS_ARE_SAME). 렌더 정점
// 용접의 UV 임계값(MeshUvsSameThreshold)과 다르다.
inline constexpr float LightmapUvSameThreshold = MeshPointsSameThreshold;

// 잇기 상대가 없음 표지다.
inline constexpr int32 LightmapNoJoin = -1;

// chart 잇기 방향 수다(왼쪽·오른쪽·아래·위 — UE Join[]).
inline constexpr uint32 LightmapJoinSides = 4;

// chart 하나다(UE FMeshChart). 삼각형은 정렬된 삼각형 배열의 [firstTri, lastTri)다.
struct LightmapChart {
    uint32 firstTri = 0;
    uint32 lastTri = 0;
    Vec2 minUv{};
    Vec2 maxUv{};
    float uvArea = 0.0f;
    Vec2 uvScale{};
    Vec2 worldScale{};
    float uvLengthSum = 0.0f;
    float worldLengthSum = 0.0f;
    Vec2 packingScaleU{};
    Vec2 packingScaleV{};
    Vec2 packingBias{};
    int32 join[LightmapJoinSides] = {LightmapNoJoin, LightmapNoJoin, LightmapNoJoin,
                                     LightmapNoJoin};
    // 처음 chart 순서의 번호다(정렬을 그 순서로 되돌리고 같은 키의 순서를 정한다).
    int32 id = 0;
};

// chart 찾기 결과다. texCoords는 잇기로 옮긴 UV(wedge마다), sortedTris는 chart 순서의 삼각형
// 번호다.
struct LightmapCharts {
    explicit LightmapCharts(Allocator& allocator) noexcept
        : texCoords(allocator), sortedTris(allocator), charts(allocator) {
    }

    Array<Vec2> texCoords;
    Array<uint32> sortedTris;
    Array<LightmapChart> charts;
};

// 성분 접근이다(UE FVector2f[axis]).
inline float& AxisComponent(Vec2& value, uint32 axis) noexcept {
    return axis == 0 ? value.x : value.y;
}

inline float AxisComponent(const Vec2& value, uint32 axis) noexcept {
    return axis == 0 ? value.x : value.y;
}

// UE FChartFinder::FindCharts(CHART_JOINING, 판 10)다. 오류: 할당 실패.
Result<void> FindLightmapCharts(const LightmapUvLayoutInput& input, Allocator& scratch,
                                LightmapCharts& out) noexcept;

} // namespace rocks::mesh_build
