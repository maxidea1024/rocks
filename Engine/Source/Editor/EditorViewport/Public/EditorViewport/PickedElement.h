#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

namespace rocks::render {

struct EditorPickResult;

} // namespace rocks::render

namespace rocks::editor {

// 고르기의 답에서 누른 자리의 요소 id다. 누른 칸에 없으면 가장 가까운 칸의 것이고, 아무 데도 없으면
// 0이다. point는 요청한 출력 픽셀이다(EditorPreviewPick::point).
ROCKS_EDITORVIEWPORT_API uint32 NearestPickedElement(const render::EditorPickResult& result,
                                                     IntVec2 point) noexcept;

} // namespace rocks::editor
