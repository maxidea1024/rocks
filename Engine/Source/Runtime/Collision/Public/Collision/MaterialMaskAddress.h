#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 물리 재질 마스크의 UV가 [0, 1] 밖일 때의 규칙이다(Docs/Design/PhysicsModule 14.3절, UE
// TextureAddress의 Wrap·Clamp·Mirror).
ROCKS_ENUM()
enum class MaterialMaskAddress : uint8 {
    Wrap,
    Clamp,
    Mirror
};

} // namespace rocks
