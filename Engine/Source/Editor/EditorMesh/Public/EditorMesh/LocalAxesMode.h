#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 마름모와 로컬 축을 그리는 소켓이다(Docs/Design/MeshEditor 17.5절 6, UE ELocalAxesMode).
ROCKS_ENUM()
enum class LocalAxesMode : uint8 {
    None = 0,
    Selected ROCKS_ENUMERATOR(DisplayName = "Selected Only") = 1,
    All = 2
};

} // namespace rocks::editor
