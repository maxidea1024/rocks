#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 내보낼 메시의 종류다(Docs/Design/Foliage 19.2절 — UE EPVExportMeshType).
ROCKS_ENUM()
enum class PlantExportMeshType : uint8 {
    // 본이 있어 바람에 휜다.
    Skeletal,
    Static
};

} // namespace rocks::plant
