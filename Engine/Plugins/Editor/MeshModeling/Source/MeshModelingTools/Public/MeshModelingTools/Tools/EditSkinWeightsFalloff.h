#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Edit Skin Weights 붓이 가운데에서 정점까지의 거리를 재는 법이다(UE EWeightBrushFalloffMode).
ROCKS_ENUM()
enum class EditSkinWeightsFalloff : uint8 {
    // 겉을 따라간 거리다. 겹친 입술의 반대쪽에는 닿지 않는다.
    Surface,
    // 곧은 거리다.
    Volume
};

} // namespace rocks::editor
