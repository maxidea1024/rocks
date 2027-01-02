#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Material/MaterialInstance.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Texture/Texture.h>

namespace rocks::plant {

// 나무껍질 시트에서 구운 그림 한 장이다.
ROCKS_STRUCT()
struct PlantBakedTexture {
    ROCKS_GENERATED_BODY()

    explicit PlantBakedTexture(Allocator& allocator) noexcept
        : name(allocator), texture(allocator) {
    }

    // 채널의 이름이다. Custom이면 사람이 적은 것이다.
    ROCKS_PROPERTY() String name;
    ROCKS_PROPERTY() SoftObjectRef<Texture2D> texture;
};

// Bark Sheet 노드 하나가 마지막으로 구운 것이다(Docs/Design/Foliage 20.7절). 바뀐 것이 없으면
// 다시 굽지 않는다.
ROCKS_STRUCT()
struct PlantBarkRecord {
    ROCKS_GENERATED_BODY()

    explicit PlantBarkRecord(Allocator& allocator) noexcept
        : textures(allocator), material(allocator) {
    }

    // 이 기록을 적은 그래프 에셋이다. 다르면 그래프를 복사할 때 따라온 기록이라 쓰지 않는다.
    ROCKS_PROPERTY() Guid graph;
    ROCKS_PROPERTY() Guid node;
    ROCKS_PROPERTY() Array<PlantBakedTexture> textures;
    // 그림을 넣은 머티리얼이다.
    ROCKS_PROPERTY() SoftObjectRef<MaterialInstance> material;
    // 그림을 정하는 것의 해시다. 0이면 마지막 굽기가 끝나지 못했다.
    ROCKS_PROPERTY() ContentHash fingerprint {};
};

} // namespace rocks::plant
