#pragma once

#include <Cloth/ClothEnvironmentConvex.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PhysicsAssets/SimpleCollision.h>

namespace rocks {

// body 형상 원천 하나의 천 환경 몫이다(Docs/Design/ClothSimulation 13.4.7절·13.4.9절 —
// CXD43·CXD45). 천 환경 충돌(collideWithEnvironment)이 WorldStatic body를 외부 충돌로 바꿀 때
// AppendClothEnvironmentCollision의 입력이 된다. 정적 메시 로드 사본(StaticMeshLoadInfo)과
// physics asset 로드 사본의 body(PhysicsAssetBodyShared)가 에셋 범위에서 한 번 만들고(게임
// 스레드는 에셋 객체를 읽지 않는다) 같은 에셋을 쓰는 컴포넌트가 나눈다. 만든 뒤 바꾸지 않는다.
//
// 사용 예(천 쪽 — 사본이 있을 때):
//   ClothEnvironmentBody body;
//   body.geometry = &environment.geometry;
//   body.convexes = environment.convexes.View();
//   body.triangleMeshCount = environment.triangleMeshCount;
struct ClothEnvironmentGeometry {
    explicit ClothEnvironmentGeometry(Allocator& allocator) noexcept
        : geometry(allocator), convexes(allocator) {
    }

    // 원천 단순 충돌 사본이다(scale 전 cm — 정적 메시는 메시 공간 simpleCollision, physics asset
    // body는 뼈 공간 geometry).
    SimpleCollision geometry;
    // geometry.convexes 차례의 convex 캐시다(점을 읽지 않은 convex는 present 거짓 — Release).
    Array<ClothEnvironmentConvex> convexes;
    // 복잡 충돌 삼각형 메시 수다(정적 메시는 삼각형이나 쿠킹 메시가 있으면 1 — UE
    // TriMeshGeometries.Num(), physics asset body는 0).
    uint32 triangleMeshCount = 0;
};

} // namespace rocks
