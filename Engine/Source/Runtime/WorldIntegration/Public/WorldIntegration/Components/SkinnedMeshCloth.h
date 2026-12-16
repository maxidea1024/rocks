#pragma once

#include <Cloth/ClothCollisionData.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>

namespace rocks {

// 로드 사본에 담은 천 하나다(Docs/Design/ClothSimulation 13.3.14절). 메시 천 데이터를 복사한 값과
// 그 천 physics asset에서 꺼낸 충돌이다. 컴포넌트 천 인스턴스가 ClothSolver::AddCloth에 넘긴다.
//
// 사용 예:
//   const SkinnedMeshCloth& cloth = shared.cloth[dataIndex];
//   auto added = solver.AddCloth(*cloth.data, frame,
//                                cloth.hasCollision ? &cloth.collision : nullptr);
//
// 수명: 할당기는 이 값보다 오래 살아야 한다. 스레드: 사본을 만든 뒤에는 여러 스레드가 읽어도
// 된다.
struct SkinnedMeshCloth {
    explicit SkinnedMeshCloth(Allocator& allocator) noexcept : collision(allocator) {
    }

    // 복사한 천 데이터다(CopyClothingData — physicsAsset은 null). ClothingData가 ObjectRef를 들어
    // 옮길 수 없어 따로 할당한다. 사본 안에서는 늘 있다.
    UniquePtr<ClothingData> data;
    // 천 physics asset에서 꺼낸 충돌 형상이다(hasCollision이 거짓이면 빈다).
    ClothCollisionData collision;
    // 천에 physics asset이 있었는지다. 거짓이면 AddCloth 충돌 인자는 null이다(UE도 충돌체 없이
    // 만든다).
    bool hasCollision = false;
};

} // namespace rocks
