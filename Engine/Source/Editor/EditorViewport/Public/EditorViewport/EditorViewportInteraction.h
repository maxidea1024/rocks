#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <EditorViewport/EditorViewportNavigation.h>

namespace rocks::editor {

// viewport 안 포인터 자리다: pixel은 viewport 물리 픽셀(왼쪽 위 0 — EditorViewportProjection과
// 같다), dpiScale은 논리 픽셀당 물리 픽셀이다.
struct EditorViewportPointer {
    Vec2d pixel{};
    float dpiScale = 1.0f;
    EditorViewportModifiers modifiers{};
    uint32 user = 0;
};

// viewport 입력 hook이다(Docs/Design/RocksStrata 42.8절 2 STD251 — UE FEditorViewportClient::
// InputKey가 모드 도구·gizmo에 먼저 주는 자리). EditorViewportView가 카메라 조작보다 먼저 왼쪽
// 누름을 준다. 받으면(참) 그 누름의 끌기·뗌도 여기로 오고 카메라 조작은 그 누름을 모른다.
//
// 사용 예(레벨 viewport gizmo):
//   class LevelViewportGizmo final : public EditorViewportInteraction { ... };
//   view->SetInteraction(&gizmo);   // 요소보다 오래 살거나 부서지기 전에 null로 푼다
//
// 셸 UI 스레드 전용이다. 처리기 안에서 SetInteraction을 바꾸지 않는다.
class EditorViewportInteraction {
public:
    virtual ~EditorViewportInteraction() = default;

    // 왼쪽 단추 누름이다(다른 단추가 눌려 있지 않을 때만 온다). 받으면 참이다.
    virtual bool OnLeftDown(const EditorViewportPointer& pointer) noexcept = 0;
    // 받은 누름의 끌기다.
    virtual void OnLeftDrag(const EditorViewportPointer& pointer) noexcept = 0;
    // 받은 누름의 뗌이다.
    virtual void OnLeftUp(const EditorViewportPointer& pointer) noexcept = 0;
    // 받은 누름이 뗌 없이 끝났다(capture·초점을 잃음 — 지금 값으로 끝낸다).
    virtual void OnLeftLost() noexcept = 0;
    // 단추 없이 움직인 자리다. 빈 값이면 포인터가 viewport를 떠났다.
    virtual void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept = 0;
};

} // namespace rocks::editor
