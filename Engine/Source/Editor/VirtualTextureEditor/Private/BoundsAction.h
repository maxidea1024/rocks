#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 속성 창의 "Transform From Bounds" 버튼이 하는 일이다(Docs/Design/VirtualTexture 9.1.1절).
enum class BoundsAction : uint8 {
    // 가상 텍스처 볼륨을 그리는 물체의 범위에 맞춘다.
    SetVolumeBounds,
    // BoundsCopyComponent의 두 버튼이다.
    CopyRotation,
    CopyBounds
};

} // namespace rocks::editor
