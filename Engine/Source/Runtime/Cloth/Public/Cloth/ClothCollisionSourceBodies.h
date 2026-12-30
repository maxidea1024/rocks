#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Cloth/ClothCollisionSourceShapes.h>

namespace rocks {

// physics asset 하나의 충돌 원천 몸이다(Docs/Design/ClothSimulation 13.4.4절 — UE
// FClothCollisionSource 캐시의 에셋 몫). 에셋 범위에서 ExtractClothCollisionSourceBodies로 한 번
// 꺼내고, 원천 메시가 바뀔 때마다 BindClothCollisionSource로 그 메시 뼈에 묶는다.
//
// 사용 예:
//   ClothCollisionSourceBodies bodies(allocator);
//   if (auto made = ExtractClothCollisionSourceBodies(asset, bodies); !made) { ... }
//   ClothCollisionSourceShapes cache(allocator);
//   if (auto bound = BindClothCollisionSource(bodies, meshBoneNames, cache); !bound) { ... }
struct ClothCollisionSourceBodies {
    explicit ClothCollisionSourceBodies(Allocator& allocator) noexcept
        : boneNames(allocator), shapes(allocator) {
    }

    // body 차례의 뼈 이름이다(physics asset body 차례).
    Array<Name> boneNames;
    // body 차례의 구·연결이다. 구 bone은 body 번호(boneNames 번호)이고 값은 그 body 뼈
    // 공간(cm)이다. 한 body의 구·연결은 이어져 있고 연결은 같은 body의 구만 잇는다.
    ClothCollisionSourceShapes shapes;
};

} // namespace rocks
