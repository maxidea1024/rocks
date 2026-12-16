#pragma once

#include <Cloth/ClothEnvironmentConvex.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PhysicsAssets/SimpleCollision.h>

namespace rocks {

// 정적 메시 로드 사본의 천 환경 몫이다(Docs/Design/ClothSimulation 13.4.7절 — CXD43). 천 환경
// 충돌(collideWithEnvironment)이 이 메시를 쓰는 WorldStatic 컴포넌트를 외부 충돌로 바꿀 때
// AppendClothEnvironmentCollision의 입력이 된다. ReadStaticMeshLoadInfo가 에셋 범위에서 한 번
// 만들고(게임 스레드는 에셋 객체를 읽지 않는다) 같은 메시를 쓰는 컴포넌트가 나눈다. 만든 뒤
// 바꾸지 않는다.
//
// 사용 예(천 쪽 — 사본이 있을 때):
//   ClothEnvironmentBody body;
//   body.geometry = &environment.geometry;
//   body.convexes = environment.convexes.View();
//   body.triangleMeshCount = environment.triangleMeshCount;
struct StaticMeshClothEnvironment {
    explicit StaticMeshClothEnvironment(Allocator& allocator) noexcept
        : geometry(allocator), convexes(allocator) {
    }

    // 메시 단순 충돌 사본이다(scale 전 cm, 메시 공간 — StaticMesh simpleCollision).
    SimpleCollision geometry;
    // geometry.convexes 차례의 convex 캐시다(점을 읽지 않은 convex는 present 거짓 — Release).
    Array<ClothEnvironmentConvex> convexes;
    // 복잡 충돌 삼각형 메시 수다(삼각형이나 쿠킹 메시가 있으면 1 — UE TriMeshGeometries.Num()).
    uint32 triangleMeshCount = 0;
};

} // namespace rocks
