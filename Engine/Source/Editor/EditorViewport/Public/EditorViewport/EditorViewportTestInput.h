#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <UiCore/Element.h>

namespace rocks::editor {

class EditorViewportView;

// view의 물리 픽셀 pixel에 왼쪽 단추의 마우스 이벤트를 창으로 보낸다. 셸 self-test가 사용자와 같은
// 길로 viewport를 누르고 끌 때 쓴다(Docs/Design/RocksStrata/51-EditorModes.ko.md 51.9절). view가
// 창에 놓이지 않았거나 아직 배치하지 않았거나 창이 이벤트를 처리하지 못하면 거짓이다. UI 스레드
// 전용이다.
//
// 사용 예:
//   if (SendEditorViewportPointer(view, ui::PointerEventType::Down, from) &&
//       SendEditorViewportPointer(view, ui::PointerEventType::Move, to) &&
//       context.drawFrames.Execute() &&
//       SendEditorViewportPointer(view, ui::PointerEventType::Up, to)) { ... }
ROCKS_EDITORVIEWPORT_API bool SendEditorViewportPointer(const EditorViewportView& view,
                                                        ui::PointerEventType type,
                                                        const Vec2d& pixel) noexcept;

// 이동 gizmo의 축을 끄는 자리다(view의 물리 픽셀).
struct EditorViewportGizmoGrab {
    Vec2d from{};
    Vec2d to{};
};

// frame에 보이는 이동 gizmo에서 화면에 가장 길게 보이는 축의 화살표를 잡아, 축을 따라 distance
// 픽셀만큼 끄는 자리다. 화살표나 끝 자리가 화면 밖인 축은 뺀다. 잡을 축이 없으면 빈 값이다.
//
// 사용 예:
//   const auto grab = FindGizmoMoveGrab(view, tool.Gizmo().Frame().Value(), 40.0);
//   if (grab && SendEditorViewportPointer(view, ui::PointerEventType::Down, grab->from)) { ... }
ROCKS_EDITORVIEWPORT_API Optional<EditorViewportGizmoGrab>
FindGizmoMoveGrab(const EditorViewportView& view, const EditorViewportGizmoFrame& frame,
                  double distance) noexcept;

} // namespace rocks::editor
