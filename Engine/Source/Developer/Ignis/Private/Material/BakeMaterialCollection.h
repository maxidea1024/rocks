#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>

// 조합이 읽는 파라미터 컬렉션 하나의 자리다(Docs/Design/Ignis 14.9.3절 "컬렉션" —
// BakeMaterialValues::collectionVectors 안의 구간).
namespace rocks::bake_material {

struct BakeMaterialCollection {
    // 컬렉션 에셋 id다(IR CollectionValue 즉시값 [0]·[1]).
    Guid asset;
    uint32 firstVector = 0;
    uint32 vectorCount = 0;
};

} // namespace rocks::bake_material
