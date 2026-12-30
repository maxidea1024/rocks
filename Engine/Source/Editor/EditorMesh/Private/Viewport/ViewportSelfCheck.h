#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Element;
class ToolBarComboButton;

} // namespace rocks::ui

namespace rocks::editor {

class EditorPreviewViewport;
struct PanelSelfCheckContext;

// 메시 편집기의 셸 self-test들이 미리보기 viewport를 조작할 때 함께 쓰는
// 함수다(Docs/Design/MeshEditor 16.6·17.5절). context의 drawFrames가 있어야 한다. UI 스레드
// 전용이다.
//
// 사용 예:
//   if (ClickViewportAt(viewport, joint, context)) { ... 고른 것을 본다 ... }

// 장면의 바뀜이 화면에 보일 때까지 프레임을 돌린다. 요소는 다음 장면 프레임에 실리고 그 프레임의
// 그림은 한 번 더 그린 뒤에 보인다.
bool DrawViewportScene(const PanelSelfCheckContext& context) noexcept;

// 지금 카메라의 투영이다. 화면에 놓이지 않았으면 빈 값이다.
Optional<EditorViewportProjection>
ViewportProjectionOf(const EditorPreviewViewport& viewport) noexcept;

// viewport의 픽셀 pixel에 왼쪽 단추의 마우스 이벤트를 보낸다.
bool SendViewportPointer(const EditorPreviewViewport& viewport, ui::PointerEventType type,
                         const Vec2d& pixel) noexcept;

// point(World)가 보이는 자리를 왼쪽 단추로 누르고 고르기의 답이 올 때까지 프레임을 돌린다. 카메라
// 뒤이거나 답이 오지 않으면 거짓이다.
bool ClickViewportAt(const EditorPreviewViewport& viewport, const Vec3d& point,
                     const PanelSelfCheckContext& context) noexcept;

// viewport 툴바의 Show 콤보다(없으면 null). 그리는 동안 툴바가 다시 지어질 수 있어 쓸 때마다
// 찾는다.
ui::ToolBarComboButton* FindViewportShowCombo(ui::Element& viewport) noexcept;

} // namespace rocks::editor
