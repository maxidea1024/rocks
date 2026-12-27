#pragma once

#include <Core/Result.h>

namespace rocks::ui {

class CommandList;

} // namespace rocks::ui

namespace rocks::editor {

class EditorViewportDisplay;
class EditorViewportView;

// 보기 명령(보기 종류 일곱, 보기 모드 여섯, Use Defaults, Realtime, 노출, Grid)의 동작을 list에
// 넣는다(Docs/Design/ RocksStrata 48.4절 4 — UE SEditorViewport::BindCommands). 레벨 viewport와
// 에셋 미리보기가 같은 명령을 쓴다. Frame Selected와 gizmo 명령은 쓰는 쪽이 넣는다.
//
// view는 list의 명령을 부르는 동안 살아야 한다(viewport 패널이 둘을 함께 쥔다). 오류: 명령 셋에
// 없는 id NotFound, 할당 실패 — ui::CommandList::Map의 오류.
//
// 사용 예:
//   auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *set, bindings);
//   if (auto mapped = MapEditorViewportViewCommands(*list.Value(), *view); !mapped) { ... }
ROCKS_EDITORVIEWPORT_API Result<void>
MapEditorViewportViewCommands(ui::CommandList& list, EditorViewportView& view) noexcept;

// 위 명령 가운데 보기 모드 여섯과 Use Defaults만 넣는다(37.20절 — 카메라가 없는 화면, Tryout 게임
// 화면). display와 오류는 위와 같다.
ROCKS_EDITORVIEWPORT_API Result<void>
MapEditorViewportDisplayCommands(ui::CommandList& list, EditorViewportDisplay& display) noexcept;

} // namespace rocks::editor
