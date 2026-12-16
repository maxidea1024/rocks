#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Cloth/ClothCollisionConnection.h>
#include <Cloth/ClothCollisionSphere.h>

namespace rocks {

// 충돌 원천 하나(다른 skeletal mesh 컴포넌트의 physics asset)의 캐시다(UE FClothCollisionSource
// CachedSpheres·CachedSphereConnections — Docs/Design/ClothSimulation 11.7.6절). 구와 연결만 둔다.
// 구 bone은 원천 메시 뼈 번호(ClothCollisionData와 달리 usedBones 번호가 아니다)이고 값은 그 뼈
// 공간(cm)이다.
//
// 사용 예:
//   ClothCollisionSourceShapes cache(allocator);
//   if (auto made = ExtractClothCollisionSource(asset, sourceBoneNames, cache); !made) { ... }
//   // 프레임마다 AppendClothCollisionSource(cache, sourceBones, sourceToCloth, external)
//
// 원천 메시가 바뀌면 다시 만든다(UE CachedSkeletalMesh 비교 — 컴포넌트 일).
struct ClothCollisionSourceShapes {
    explicit ClothCollisionSourceShapes(Allocator& allocator) noexcept
        : spheres(allocator), connections(allocator) {
    }

    // 구다. 연결 끝인 구는 캡슐에만 쓰인다.
    Array<ClothCollisionSphere> spheres;
    // 구 둘을 잇는 캡슐(반경이 다르면 테이퍼드 캡슐)이다. 번호는 spheres 번호다.
    Array<ClothCollisionConnection> connections;
};

} // namespace rocks
