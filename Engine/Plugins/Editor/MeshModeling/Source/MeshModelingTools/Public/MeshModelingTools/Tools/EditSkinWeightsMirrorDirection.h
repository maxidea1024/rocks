#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 가중치를 어느 쪽으로 옮기는가다(UE EMirrorDirection — Docs/Design/MeshModeling 7.5절).
ROCKS_ENUM()
enum class EditSkinWeightsMirrorDirection : uint8 {
    PositiveToNegative ROCKS_ENUMERATOR(DisplayName = "+ to -"),
    NegativeToPositive ROCKS_ENUMERATOR(DisplayName = "- to +")
};

} // namespace rocks::editor
