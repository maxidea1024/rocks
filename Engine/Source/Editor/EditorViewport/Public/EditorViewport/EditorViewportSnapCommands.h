#pragma once

#include <Core/Result.h>

namespace rocks::ui {

class CommandList;

} // namespace rocks::ui

namespace rocks::editor {

class EditorViewportSnapping;

// 스냅 명령의 동작을 list에 넣는다(Docs/Design/RocksStrata 42.11절 3): 이동·회전·크기 격자와 표면
// 스냅 켜고 끄기, 면에 맞춰 돌리기, 이동 격자와 회전 각도를 한 칸 줄이고 키우기. X와 Z를 누르고
// 있는 동작은 EditorViewportSnapKeys가 한다.
//
// snapping은 list보다 오래 산다. 오류: list.Map의 오류.
//
// 사용 예:
//   if (auto mapped = MapEditorViewportSnapCommands(*list, snapping); !mapped) { return mapped; }
ROCKS_EDITORVIEWPORT_API Result<void>
MapEditorViewportSnapCommands(ui::CommandList& list, EditorViewportSnapping& snapping) noexcept;

// 레벨 viewport에만 있는 스냅(Actor)을 더 넣는다. 계약은 위와 같다.
ROCKS_EDITORVIEWPORT_API Result<void>
MapEditorViewportLevelSnapCommands(ui::CommandList& list,
                                   EditorViewportSnapping& snapping) noexcept;

} // namespace rocks::editor
