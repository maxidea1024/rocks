#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 고른 것과 그 정점의 가중치에 하는 명령이다(Docs/Design/MeshModeling 7.3절, 7.4절, 7.7절). 값은
// EditSkinWeightsToolSettings에서 읽는다.
enum class EditSkinWeightsCommand : uint8 {
    GrowSelection,
    ShrinkSelection,
    FloodSelection,
    SelectBorder,
    SelectByInfluenceCount,
    Add,
    Replace,
    Average,
    Relax,
    Mirror,
    Normalize,
    Hammer,
    Prune,
    Clamp,
    Copy,
    Paste
};

} // namespace rocks::editor
