#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// BoundsCopyComponent가 변환을 옮기지 못한 까닭이다(Docs/Design/VirtualTexture 9.1.1절).
enum class BoundsCopyProblem : uint8 {
    None,
    // boundsSourceActor가 비었다.
    NoSource,
    // boundsSourceActor가 가리키는 Actor가 World에 없다.
    SourceMissing,
    // 두 Actor 가운데 하나에 root component가 없다.
    NoRoot,
    // 가져올 Actor에 크기가 있는 물체가 없다.
    NothingToCopy,
    // 자기 Actor에 크기가 있는 component가 없다. keepOwnBoundsScale일 때만 있다.
    NoOwnBounds,
    // 붙은 부모의 크기나 기울기 때문에 그 자리에 놓을 수 없다.
    ParentPlacement
};

} // namespace rocks::editor
