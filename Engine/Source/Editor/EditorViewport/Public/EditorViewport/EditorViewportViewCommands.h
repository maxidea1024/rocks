#pragma once

#include <Core/Result.h>

namespace rocks::ui {

class CommandList;

} // namespace rocks::ui

namespace rocks::editor {

class EditorViewportView;

// 보기 명령(보기 종류 일곱, 보기 모드 여섯, Realtime, Grid)의 동작을 list에 넣는다(Docs/Design/
// RocksStrata 48.4절 4 — UE SEditorViewport::BindCommands). 레벨 viewport와 에셋 미리보기가 같은
// 명령을 쓴다. Frame Selected와 gizmo 명령은 쓰는 쪽이 넣는다.
//
// view는 list의 명령을 부르는 동안 살아야 한다(viewport 패널이 둘을 함께 쥔다). 오류: 명령 셋에
// 없는 id NotFound, 할당 실패 — ui::CommandList::Map의 오류.
//
// 사용 예:
//   auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *set, bindings);
//   if (auto mapped = MapEditorViewportViewCommands(*list.Value(), *view); !mapped) { ... }
ROCKS_EDITORVIEWPORT_API Result<void>
MapEditorViewportViewCommands(ui::CommandList& list, EditorViewportView& view) noexcept;

} // namespace rocks::editor
