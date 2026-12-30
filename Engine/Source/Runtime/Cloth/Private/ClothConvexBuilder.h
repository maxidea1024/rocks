#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include "ClothConvexPlane.h"

// UE Chaos FConvexBuilder(Build·MergeFaces·MergeColinearEdges)를 옮긴 것이다
// (Docs/Design/ClothSimulation 11.5.6–11.5.7절). UE 쿠킹이 만드는 FConvex의 평면·면 정점 번호·점을
// 같은 차례로 만든다.
namespace rocks::cloth_convex {

// Chaos convex 면 결과다. 면 i의 평면은 planes[i], 정점 번호는 faces[i](vertices 칸)이다.
struct ClothConvexFaces {
    explicit ClothConvexFaces(Allocator& allocator) noexcept
        : planes(allocator), faces(allocator), vertices(allocator) {
    }

    Array<ClothConvexPlane> planes;
    Array<Array<int32>> faces;
    Array<Vec3> vertices;
};

// UE FConvexBuilder::Build(11.5.6절): 점 셋·평면 점은 두께 0.1 프리즘으로 바꾸고, 점이 4개 이상이면
// hull 면마다 감김을 뒤집어 평면·면·점을 만든다. 만들 수 없으면(점 0–2개·무효 삼각형·hull 실패)
// 결과가 비고 Warning을 남긴다(점 0개는 남기지 않음). out은 이전 내용을 버린다. 할당 실패만 오류다.
Result<void> BuildClothConvexRaw(Span<const Vec3> points, ClothConvexFaces& out) noexcept;

// UE FConvexBuilder::MergeFaces(11.5.7절): 법선이 거의 같고 서로의 평면에서 distanceThreshold 안인
// 면을 합치고, 면마다 정점을 법선 기준 반시계로 정렬해 안쪽 정점을 뺀 뒤 3개 미만 면을 지운다.
ROCKS_CLOTH_API Result<void> MergeClothConvexFaces(ClothConvexFaces& faces,
                                                   float distanceThreshold) noexcept;

// UE FConvexBuilder::MergeColinearEdges(11.5.7절): 어느 면에서도 꺾이지 않는 정점(이웃 두 변의 cos
// ≥ 1 − angleToleranceCos)을 지우고 번호를 다시 매긴다. 3개 미만이 된 면은 평면과 함께 지운다.
ROCKS_CLOTH_API Result<void> MergeClothConvexColinearEdges(ClothConvexFaces& faces,
                                                           float angleToleranceCos) noexcept;

// UE FConvex(점, margin) 생성자의 면 만들기다: BuildClothConvexRaw → MergeClothConvexFaces(1) →
// MergeClothConvexColinearEdges(1e-6). 예: 정육면체 꼭짓점 8개 → 면 6개(정점 4개씩)·점 8개.
ROCKS_CLOTH_API Result<void> MakeClothConvexFaces(Span<const Vec3> points,
                                                  ClothConvexFaces& out) noexcept;

} // namespace rocks::cloth_convex
