#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 본문 노드가 낸 색인 태그 하나다(Docs/Design/Terrain 3.10.4절 TN4d — (key, value, asset id)
// 순·중복 없음). 값은 글(value)이거나 에셋(asset)이다. 파생 에셋
// 태그(Docs/Design/AssetSystem 23.2절)만 둘을 함께 쓴다: asset은 원본, value는 레시피의 값이다.
ROCKS_STRUCT()
struct LevelNodeTag {
    ROCKS_GENERATED_BODY()

    explicit LevelNodeTag(Allocator& allocator) noexcept
        : key(allocator), value(allocator), asset(allocator) {
    }

    ROCKS_PROPERTY() String key;
    // 글 값이다(asset이 있으면 파생 에셋 태그가 아닌 한 비어 있다).
    ROCKS_PROPERTY() String value;
    // 에셋 값이다(null이면 value를 쓴다). 참조로 두어 묶음 복제가 사본 id로 바꾼다.
    ROCKS_PROPERTY() SoftObjectRef<> asset;
};

} // namespace rocks
