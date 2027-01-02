#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Smooth 도구의 방식이다(UE ESmoothMeshToolSmoothType).
ROCKS_ENUM()
enum class SmoothToolType : uint8 {
    // 이웃의 가운데로 되풀이해 옮긴다(SmoothMesh).
    FastIterative,
    // 매끈한 자리를 한 번에 푼다(SmoothMeshImplicit).
    FastImplicit,
    // 굽음을 확산시킨다(DiffuseMesh).
    IterativeDiffusion
};

} // namespace rocks::editor
