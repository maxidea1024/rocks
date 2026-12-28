#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks {

struct TerrainBrushSpace;
struct TerrainBrushValues;
struct TerrainRegionBox;

// 지형의 정점 좌표로 옮긴 영역 상자다(Docs/Design/Terrain 8.9.7절). 복사, 붙이기, Region 붓, 화면
// 표시가 같은 계산을 쓴다.
//
// 자리는 세 가지다: 정점(지형의 정점 좌표), 상자 안의 자리(상자의 가운데가 0이고 상자의 축을 따라
// 잰 정점 수), 샘플(복사본의 칸 번호, 칸의 가운데가 정수).
//
// 사용 예:
//   auto frame = TerrainRegionFrame::Of(box, space);
//   const IntVec2 samples = frame.Value().SampleCount();
//   const Vec2d vertex = frame.Value().SampleVertex(IntVec2(0, 0), samples);
struct ROCKS_TERRAINTOOLS_API TerrainRegionFrame {
    // 가운데의 정점 좌표다.
    Vec2d center;
    // 상자의 X축 방향이다(정점 좌표, 길이 1). Y축은 이것을 +90도 돌린 것이다.
    Vec2d axisX{1.0, 0.0};
    // 정점 수로 잰 크기다. 1 이상이다: 한 정점 간격보다 작은 상자는 한 정점을 덮는 크기로 본다.
    Vec2d size{1.0, 1.0};
    bool flipsX = false;
    bool flipsY = false;
    // 바닥의 로컬 높이와, 바닥에서 천장까지의 로컬 높이다.
    double baseHeight = 0.0;
    double heightRange = 1.0;

    // 오류: 유한하지 않은 값, 0 이하인 높이, scale이 0인 지형은 InvalidArgument.
    static Result<TerrainRegionFrame> Of(const TerrainRegionBox& box,
                                         const TerrainBrushSpace& space) noexcept;

    Vec2d ToBox(const Vec2d& vertex) const noexcept;
    Vec2d ToVertex(const Vec2d& inBox) const noexcept;

    // 상자를 정점 간격으로 나눈 샘플 수다. 한 변은 int32의 최대에서 멈춘다.
    IntVec2 SampleCount() const noexcept;

    // samples로 나눈 샘플 하나의 가운데다. 뒤집기는 보지 않는다(복사는 뒤집지 않는다 — UE).
    Vec2d SampleVertex(IntVec2 sample, IntVec2 samples) const noexcept;

    // vertex에 붙일 값이 있는 샘플 자리다. 뒤집은 축은 거꾸로 센다.
    Vec2d SampleAt(const Vec2d& vertex, IntVec2 samples) const noexcept;

    // 로컬 높이와 상자의 높이(바닥 0, 천장 1) 사이를 옮긴다. 자르지 않는다.
    double ToBoxHeight(double localHeight) const noexcept {
        return (localHeight - baseHeight) / heightRange;
    }

    double ToLocalHeight(double boxHeight) const noexcept {
        return baseHeight + boxHeight * heightRange;
    }

    // 상자가 걸치는 정점 가운데 extent 안의 것이다(max는 들지 않는다). 없으면 비어 있다.
    IntRect Vertices(const IntRect& extent) const noexcept;

    // Region 붓의 값이다(UE LandscapeEdModeBrushes.cpp:838–937). 상자 안의 정점이 1이고,
    // isSmooth면 상자 폭의 절반의 falloff(0–1)만큼 가장자리가 줄어든다. 덮는 정점이 없으면 out은
    // 빈다. 오류: 0–1 밖의 falloff는 InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> Evaluate(bool isSmooth, float falloff, const IntRect& extent,
                          TerrainBrushValues& out) const noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
