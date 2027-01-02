#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks::plant {

// 내보낸 메시의 슬롯과 그때 그래프가 준 머티리얼이다. 사람이 바꾼 것을 지켰으면 메시에 적은 것과
// 다르다. 적은 것을 남기면 다음에 내보낼 때 바꾼 것인지 알 수 없다.
ROCKS_STRUCT()
struct PlantExportedSlot {
    ROCKS_GENERATED_BODY()

    explicit PlantExportedSlot(Allocator& allocator) noexcept
        : name(allocator), material(allocator) {
    }

    // MeshMaterialSlot::importedSlotName이다.
    ROCKS_PROPERTY() String name;
    ROCKS_PROPERTY() SoftObjectRef<MaterialBase> material;
};

// Export 노드 하나가 마지막으로 만든 것이다(Docs/Design/Foliage 19.5절). 다시 내보낼 때 사람이
// 메시에서 바꾼 것과 그래프에서 바꾼 것을 가린다.
ROCKS_STRUCT()
struct PlantExportRecord {
    ROCKS_GENERATED_BODY()

    explicit PlantExportRecord(Allocator& allocator) noexcept
        : mesh(allocator), skeleton(allocator), physics(allocator), slots(allocator) {
    }

    // 이 기록을 적은 그래프 에셋이다. 다르면 그래프를 복사할 때 따라온 기록이라 쓰지 않는다.
    ROCKS_PROPERTY() Guid graph;
    ROCKS_PROPERTY() Guid node;
    ROCKS_PROPERTY() SoftObjectRef<Asset> mesh;
    // 아래 둘은 만든 적이 없으면 비었다. 충돌을 꺼 메시에서 떼어 낸 물리 에셋도 남는다.
    ROCKS_PROPERTY() SoftObjectRef<Asset> skeleton;
    ROCKS_PROPERTY() SoftObjectRef<Asset> physics;
    ROCKS_PROPERTY() Array<PlantExportedSlot> slots;
    // 쓰고 난 에셋에서 읽은 충돌의 해시다. 만들지 않았으면 0이다.
    ROCKS_PROPERTY() ContentHash collision {};
    // 내보낸 내용의 해시다. 0이면 마지막 내보내기가 끝나지 못했다.
    ROCKS_PROPERTY() ContentHash fingerprint {};
    // 쓰고 난 메시 파일의 지문이다. 지금 파일과 다르면 그 뒤에 누가 메시를 저장했다.
    ROCKS_PROPERTY() ContentHash meshFile {};
};

} // namespace rocks::plant
