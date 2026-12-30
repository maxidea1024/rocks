#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Cloth/ClothEnvironmentConvexFace.h>

namespace rocks {

// 환경 body convex 원소 하나의 캐시다(UE 쿠킹 FConvex — Docs/Design/ClothSimulation 11.7.7절).
// BuildClothEnvironmentConvex가 원소 점을 원소 transform으로 굽고 float로 좁혀 Chaos convex 면으로
// 만든다. 값은 body 컴포넌트 공간(scale 전 cm)이고 body scale·위치는 덧붙일 때 적용한다. 점이 없는
// 원소는 present가 거짓이고(UE 쿠킹이 FConvex를 만들지 않는다 — 형상 수에도 들지 않는다), 점이
// 있는데 hull을 만들 수 없는 원소는 면·점이 빈 present 캐시다(면 없는 convex로 덧붙는다).
//
// 사용 예(형상 원천마다 한 번):
//   ClothEnvironmentConvex cache(allocator);
//   if (auto built = BuildClothEnvironmentConvex(element, geometry, cache); !built) { ... }
struct ClothEnvironmentConvex {
    explicit ClothEnvironmentConvex(Allocator& allocator) noexcept
        : faces(allocator), faceIndices(allocator), points(allocator) {
    }

    // 원소 점이 1개 이상인가(UE 쿠킹 FConvex가 있는가)다. 거짓이면 면·점이 비어야 한다.
    bool present = false;
    // 면(평면 점·법선과 정점 번호 구간)이다.
    Array<ClothEnvironmentConvexFace> faces;
    // 면 정점 번호다(points 번호).
    Array<int32> faceIndices;
    // hull 점이다(UE FConvex 정점).
    Array<Vec3> points;
};

} // namespace rocks
