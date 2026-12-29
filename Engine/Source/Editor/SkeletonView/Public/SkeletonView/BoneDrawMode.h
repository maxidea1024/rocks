#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 스켈레톤 viewport가 그리는 본이다(Docs/Design/MeshEditor 17.5절 4, UE EBoneDrawMode).
ROCKS_ENUM()
enum class BoneDrawMode : uint8 {
    None = 0,
    Selected ROCKS_ENUMERATOR(DisplayName = "Selected Only") = 1,
    SelectedAndParents ROCKS_ENUMERATOR(DisplayName = "Selected and Parents") = 2,
    SelectedAndChildren ROCKS_ENUMERATOR(DisplayName = "Selected and Children") = 3,
    SelectedAndParentsAndChildren
    ROCKS_ENUMERATOR(DisplayName = "Selected and Parents and Children") = 4,
    All ROCKS_ENUMERATOR(DisplayName = "All Hierarchy") = 5
};

} // namespace rocks::editor
