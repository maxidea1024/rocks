#pragma once

#include <Core/Result.h>

namespace rocks::ui {

class CommandList;

} // namespace rocks::ui

namespace rocks::editor {

class EditorViewportDisplay;
class EditorViewportView;

// 보기 명령(보기 종류 일곱, Common 묶음의 보기 모드, Use Defaults, Realtime, 노출, Grid)의 동작을
// list에 넣는다(Docs/Design/ RocksStrata 48.4절 4 — UE SEditorViewport::BindCommands). 레벨
// viewport와 에셋 미리보기가 같은 명령을 쓴다. Frame Selected와 gizmo 명령은 쓰는 쪽이 넣는다.
//
// view는 list의 명령을 부르는 동안 살아야 한다(viewport 패널이 둘을 함께 쥔다). 오류: 명령 셋에
// 없는 id NotFound, 할당 실패 — ui::CommandList::Map의 오류.
//
// 사용 예:
//   auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *set, bindings);
//   if (auto mapped = MapEditorViewportViewCommands(*list.Value(), *view); !mapped) { ... }
ROCKS_EDITORVIEWPORT_API Result<void>
MapEditorViewportViewCommands(ui::CommandList& list, EditorViewportView& view) noexcept;

// 위 명령 가운데 Common 묶음의 보기 모드와 Use Defaults만 넣는다(37.20절 — 카메라가 없는 화면,
// Tryout 게임 화면). display와 오류는 위와 같다.
ROCKS_EDITORVIEWPORT_API Result<void>
MapEditorViewportDisplayCommands(ui::CommandList& list, EditorViewportDisplay& display) noexcept;

// 레벨에서만 뜻이 있는 명령(Optimization 묶음의 보기 모드, 볼륨 라이트맵 표본 토글, 가상 텍스처에만
// 그리는 물체의 토글)의 동작을 list에 넣는다(Docs/Design/Ignis 14.19.7절, VirtualTexture 9.1.5절).
// 레벨 viewport만 부른다. 에셋 미리보기에는 구운 조명과 가상 텍스처 볼륨이 없고, 넣지 않은 명령은
// 메뉴와 단축키에서 빠진다. 수명과 오류는 MapEditorViewportViewCommands와 같다.
ROCKS_EDITORVIEWPORT_API Result<void>
MapEditorViewportLevelCommands(ui::CommandList& list, EditorViewportView& view) noexcept;

} // namespace rocks::editor
