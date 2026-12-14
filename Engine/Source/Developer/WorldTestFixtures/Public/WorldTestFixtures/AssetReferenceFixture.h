#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// 에셋 참조 모양 fixture다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.4절
// OutlinerActions_ReferencedAssets): 일반 AssetId, Soft 참조 배열, AssetId 키 사전. 사전 값
// struct는 스키마 차례(안정 ID 차례 — note의 ID가 weight보다 크다) 마지막 필드가 EditorOnly라
// 다음 키가 그 플래그를 물려받지 않는지(경로 단계) 본다.
ROCKS_STRUCT()
struct AssetReferenceEntry {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 weight = 0;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) int32 note = 0;
#endif
};

ROCKS_CLASS()
class AssetReferenceComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit AssetReferenceComponent(Allocator& allocator) noexcept
        : Component(allocator), list(allocator), keyed(allocator) {
    }

    ROCKS_PROPERTY() AssetId icon {};
    ROCKS_PROPERTY() Array<SoftObjectRef<>> list;
    ROCKS_PROPERTY() OrderedMap<AssetId, AssetReferenceEntry> keyed;
};

} // namespace rocks::world_fixture
