#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

// 해석기 묶음이다(Docs/Design/Ignis 14.9.2절 "묶음"). 표본점 64개를 한 번에 평가한다.
namespace rocks::bake_material {

// 묶음 하나의 칸 수다(격자 8 × 8 tile 또는 정점 64개).
inline constexpr uint32 BakeMaterialLanes = 64;

// 격자 묶음 tile의 한 변 칸 수다(칸 번호 = y × 8 + x — 행 우선, quad는 (x / 2, y / 2)).
inline constexpr uint32 BakeMaterialGridSide = 8;

// quad 한 변의 칸 수다(미분과 삼각형 자리가 quad 단위다).
inline constexpr uint32 BakeMaterialQuadLanes = 2;

// 칸 하나의 무게중심 성분 수다(b1, b2).
inline constexpr uint32 BakeMaterialBarycentrics = 2;

// 정점 단계를 평가하지 않는 동안의 꼭짓점 번호다.
inline constexpr uint32 NoBakeMaterialCorner = NumericLimits<uint32>::Max();

// 삼각형 꼭짓점 수다(정점 단계는 꼭짓점마다 한 번 — 14.9.2절 "정점 단계").
inline constexpr uint32 BakeMaterialCorners = 3;

// 묶음의 모든 칸 bit다.
inline constexpr uint64 AllBakeMaterialLanes = NumericLimits<uint64>::Max();

enum class BakeMaterialBatchKind : uint8 {
    // 격자 8 × 8 tile이다(2 × 2 quad 16개 — GPU 픽셀 quad 배치, 칸 = y × 8 + x).
    Grid = 0,
    // 정점 묶음이다(quad가 없다 — 미분 0, IGN021).
    Vertex = 1,
    // 서로 관계없는 표면 점이다(하늘 광선이 닿은 점 — 14.14.3절). 칸마다 삼각형과 무게중심이 따로
    // 있고 quad가 없다(미분 0, mip 0).
    Point = 2,
    // 표면 점을 2 × 2 quad로 묶은 것이다(HLOD의 texel마다 표본 넷 — 14.9.12절 "표본점과 mip"). 칸
    // 배치와 칸 수(늘 64)는 격자와 같고, 자리는 칸마다 삼각형과 무게중심이다. quad의 네 칸은 한
    // 삼각형이다.
    PointQuad = 3
};

struct BakeMaterialBatch {
    BakeMaterialBatchKind kind = BakeMaterialBatchKind::Grid;
    // 평가하는 칸 수다(1–64). 격자와 PointQuad는 늘 64다((quad, 삼각형) 평가 16개 — helper 칸도
    // 평가한다). 정점 묶음과 점 묶음은 더 적을 수 있다.
    uint32 laneCount = BakeMaterialLanes;
    // 격자 묶음의 칸마다 삼각형 무게중심 (b1, b2)다(칸 순서로 float 둘 — 보간 v0 + b1 · (v1 − v0) +
    // b2 · (v2 − v0)). quad 네 칸은 한 삼각형을 평가하고, 삼각형 밖을 외삽한 값일 수 있다(14.9.5절
    // quad 규칙). 정점 단계가 닿거나 공급이 픽셀 단계에서 인스턴스 기하 값을 채우는 격자 묶음은
    // null이면 안 된다(InvalidArgument). 점 묶음도 같다. 정점 묶음은 null이다.
    const float* barycentrics = nullptr;
    // 공급이 받는 꼭짓점 번호다. 평가기가 공급에 넘기는 묶음 복사본에만 쓴다(부르는 쪽은
    // NoBakeMaterialCorner로 둔다). 격자 묶음과 점 묶음의 정점 단계는 0–2이고(칸의 삼각형의 그
    // 꼭짓점 값), 그 밖에는 NoBakeMaterialCorner다(표본점 값 — 정점 묶음이면 그 정점).
    uint32 corner = NoBakeMaterialCorner;
    // 결과를 담는 칸의 bit다(칸 번호 bit). 그 삼각형이 덮은 격자 안 texel의 칸만 켠다. helper 칸과
    // 다른 삼각형의 texel은 평가하지만 담지 않는다(Pending 진단만 이 bit를 본다 — 14.9.2절).
    uint64 resultLanes = AllBakeMaterialLanes;

    // 이웃 칸이 quad를 이루는지다. 참일 때만 미분과 화면 mip이 있다.
    bool HasQuads() const noexcept {
        return kind == BakeMaterialBatchKind::Grid || kind == BakeMaterialBatchKind::PointQuad;
    }

    // 칸이 삼각형 안의 점인지다. 참이면 정점 단계를 꼭짓점마다 하고 픽셀 단계에서 보간한다.
    bool Interpolates() const noexcept {
        return kind != BakeMaterialBatchKind::Vertex;
    }
};

} // namespace rocks::bake_material
