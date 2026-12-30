#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

// UE GeometryCore TConvexHull3<float>(Solve·GetFaces, simplifier 끔)를 옮긴 것이다
// (Docs/Design/ClothSimulation 11.5.3–11.5.5절). Chaos convex 쿠킹(11.5.6절)이 같은 삼각형·면을
// 얻도록 점 배정·삼각형 번호·순회 차례까지 UE와 같게 둔다.
namespace rocks::cloth_convex {

// hull 결과다. 삼각형 t의 정점은 triangles[3t + 0…2](hull 밖 점 p는 ClothOrient3Sign(삼각형, p) >
// 0)이고, neighbors[3t + j]는 변 (정점 j, 정점 j + 1)의 건너편 삼각형이다. dimension은
// TExtremePoints3의 차원(0–3)이고 hull이 만들어지면 3이다.
struct ClothConvexHull {
    explicit ClothConvexHull(Allocator& allocator) noexcept
        : triangles(allocator), neighbors(allocator) {
    }

    Array<int32> triangles;
    Array<int32> neighbors;
    int32 dimension = 0;
};

// 점의 convex hull을 만든다(UE TConvexHull3::Solve, bSaveTriangleNeighbors 참). 점이 한 평면·한
// 직선·한 점에 있으면(차원 < 3) 거짓이고 hull은 빈다. 할당 실패만 오류다. hull은 이전 내용을
// 버린다. 예: 정육면체 꼭짓점 8개 → 삼각형 12개.
ROCKS_CLOTH_API Result<bool> SolveClothConvexHull(Span<const Vec3> points,
                                                  ClothConvexHull& hull) noexcept;

// 정확히 같은 평면인 이웃 삼각형을 다각형 면으로 묶는다(UE TConvexHull3::GetFaces). 면마다 테두리
// 정점 번호(faceVertices — 삼각형과 같은 감김)와 float 법선(faceNormals)을 끝에 붙인다. hull은
// SolveClothConvexHull이 참을 돌려준 결과이고 points는 그때 넘긴 점이다. 할당 실패만 오류다.
ROCKS_CLOTH_API Result<void> GetClothConvexHullFaces(const ClothConvexHull& hull,
                                                     Span<const Vec3> points,
                                                     Array<Array<int32>>& faceVertices,
                                                     Array<Vec3>& faceNormals) noexcept;

} // namespace rocks::cloth_convex
