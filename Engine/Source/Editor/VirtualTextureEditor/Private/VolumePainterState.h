#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks::editor {

// 볼륨에 그리는 물체를 찾은 결과다(VolumePainterSearch).
enum class VolumePainterState : uint8 {
    // 아직 다 보지 않았다.
    Unknown,
    Found,
    None,
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
