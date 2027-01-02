#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Edit Skin Weights에서 무엇으로 고치는가다(UE EWeightEditMode — Docs/Design/MeshModeling 7.1절).
ROCKS_ENUM()
enum class EditSkinWeightsEditingMode : uint8 {
    // 붓으로 칠한다.
    Brush,
    // 정점, 모서리, 면을 골라 고친다.
    Mesh,
    // 본을 움직여 변형을 본다.
    Bones
};

} // namespace rocks::editor
