#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Offset 도구의 방식이다(UE EOffsetMeshToolOffsetType).
ROCKS_ENUM()
enum class OffsetToolType : uint8 {
    // 거리를 걸음으로 나눠 민다(OffsetMesh).
    Iterative,
    // 원래 굴곡을 지키는 자리를 한 번에 푼다(OffsetMeshImplicit).
    Implicit
};

} // namespace rocks::editor
