#pragma once

#include "DebugDrawShape.h"

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// 지속 도형 등록 하나다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.5절 —
// UE PersistentShapeIds 원소). 결합이 CompilerTagKey specifier 값으로 더한다.
struct DebugDrawPortShapeKey {
    explicit DebugDrawPortShapeKey(Allocator& allocator) noexcept : key(allocator) {
    }

    DebugDrawShape shape = DebugDrawShape::Line;
    String key;
};

} // namespace rocks
