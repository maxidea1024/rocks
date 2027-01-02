#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Mesh 방식에서 누르면 잡히는 것이다(UE EComponentSelectionMode — Docs/Design/MeshModeling 7.2절).
ROCKS_ENUM()
enum class EditSkinWeightsElement : uint8 {
    Vertices,
    Edges,
    Faces
};

} // namespace rocks::editor
