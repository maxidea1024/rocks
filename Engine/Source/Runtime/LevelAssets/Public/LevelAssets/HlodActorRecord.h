#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 구운 HlodActor 하나다(Docs/Design/Hlod 2.4절). Actor 자체는 LevelHlodData::hlodLevel에 있고, 이
// 기록으로 레벨을 열지 않고 셀을 나누고 다시 구울 것을 고른다.
ROCKS_STRUCT()
struct HlodActorRecord {
    ROCKS_GENERATED_BODY()

    explicit HlodActorRecord(Allocator& allocator) noexcept
        : layer(allocator), worldLayers(allocator), assets(allocator) {
    }

    // HLOD 레벨 안 Actor의 entity다(HlodActorEntityId(layer, sourceCell)).
    ROCKS_PROPERTY() Guid entity;
    // 대신하는 셀이다(LevelHlodData::cells의 cell).
    ROCKS_PROPERTY() Guid sourceCell;
    // 만든 층 에셋(HlodLayerAsset)이다.
    ROCKS_PROPERTY() SoftObjectRef<Object> layer;
    ROCKS_PROPERTY() uint8 stage = 0;
    // 담긴 격자의 번호다(LevelHlodData::grids).
    ROCKS_PROPERTY() uint16 grid = 0;
    // 소스들의 상자(cm, 레벨 좌표)다. 결과 메시의 상자가 아니다. 셀은 이것으로 나눈다.
    ROCKS_PROPERTY() Vec3d boundsMin {};
    ROCKS_PROPERTY() Vec3d boundsMax {};
    // 소스 셀의 월드 층 에셋이다.
    ROCKS_PROPERTY() Array<SoftObjectRef<Object>> worldLayers;
    // 굽기의 입력에서 나온 값이다. 같으면 다시 굽지 않는다.
    ROCKS_PROPERTY() ContentHash key;
    // 결과의 내용에서 나온 값이다. 다음 단계의 key가 쓴다.
    ROCKS_PROPERTY() ContentHash content;
    // 이 Actor를 위해 새로 만든 에셋이다. 소스의 메시와 머티리얼은 들지 않는다.
    ROCKS_PROPERTY() Array<SoftObjectRef<Object>> assets;
};

} // namespace rocks
