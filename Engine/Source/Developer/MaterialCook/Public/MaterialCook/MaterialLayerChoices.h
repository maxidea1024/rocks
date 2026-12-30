#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// 레이어 노드가 고르게 하는 함수다(Docs/Design/MaterialEditor 15.8절). Layer Stack 노드는 자기
// 목록에 든 함수만 번역한다(UE AvailableLayers·AvailableBlends). Material Attribute Layers 노드에는
// 목록이 없다. 읽기는 ReadMaterialLayerChoices다.
struct MaterialLayerChoices {
    explicit MaterialLayerChoices(Allocator& allocator) noexcept
        : layers(allocator), blends(allocator) {
    }

    // 참이면 아래 목록에 든 것만 고를 수 있다. 목록이 비었으면 고를 것이 없다.
    bool isLimited = false;
    Array<Guid> layers;
    Array<Guid> blends;
};

} // namespace rocks
