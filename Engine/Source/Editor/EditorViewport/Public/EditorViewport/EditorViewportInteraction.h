#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <Input/InputTypes.h>

namespace rocks::editor {

enum class EditorViewportGizmoMode : uint8;

// 누른 자리에서 곧은 거리가 이 값(viewport 물리 픽셀)을 넘으면 끌기다(Docs/Design/RocksStrata
// 42.9절 1 — UE ViewportClickDragBehavior DragDistanceThreshold 2). 문턱 안의 뗌은 클릭이다.
inline constexpr double EditorViewportDragThreshold = 2.0;

// viewport 안 포인터 자리다: pixel은 viewport 물리 픽셀(왼쪽 위 0 — EditorViewportProjection과
// 같다), dpiScale은 논리 픽셀당 물리 픽셀이다.
struct EditorViewportPointer {
    Vec2d pixel{};
    float dpiScale = 1.0f;
    EditorViewportModifiers modifiers{};
    uint32 user = 0;
    // 누름·끌기·뗌의 단추다(hover에서는 뜻이 없다).
    EditorViewportButton button = EditorViewportButton::Left;
    // 펜 압력(0–1)이다. 압력이 없는 장치는 1이다.
    float pressure = 1.0f;
    // 같은 자리를 잇달아 누른 횟수다(누름에서만 뜻이 있다). 두 번 누르기의 두 번째 누름이면 2다.
    uint32 clickCount = 1;
};

// viewport 클릭이다(42.9절 2 — UE FViewportClick). 끌기 문턱을 넘지 않고, 카메라가 움직이지 않고,
// 다른 단추가 끼지 않은 왼쪽·오른쪽 누름의 뗌이다. pointer는 뗀 자리·뗄 때 수정키다.
struct EditorViewportClick {
    EditorViewportPointer pointer{};
    EditorViewportButton button = EditorViewportButton::Left;
    // 왼쪽 두 번째 누름(누름 이벤트 clickCount ≥ 2)의 클릭이다.
    bool doubleClick = false;
};

// viewport 사각형 선택이다(42.9절 2 — UE FrustumSelect·BoxSelect의 EndDrag). start·end는 viewport
// 출력 픽셀(왼쪽 위 0, [0, 크기 − 1]로 자름, 끝 포함)이고 순서는 누른 자리 → 뗀 자리다.
// modifiers는 뗄 때 값이다.
struct EditorViewportMarquee {
    IntVec2 start{};
    IntVec2 end{};
    EditorViewportModifiers modifiers{};
    bool orthographic = false;
};

// viewport 입력 hook이다(Docs/Design/RocksStrata 42.8절 2 STD251 — UE FEditorViewportClient::
// InputKey가 모드 도구·gizmo에 먼저 주는 자리). EditorViewportView가 카메라 조작보다 먼저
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

    // 키다(51장 51.5절 — 비행 조작보다 먼저). 받으면 참이고 비행 조작과 명령에는 가지 않는다.
    // 카메라를 끄는 중에 누른 키는 오지 않는다. 받은 키의 뗌은 늘 온다(초점을 잃거나 hook을 떼면
    // 그때 뗌을 준다 — 이 함수 안에서 초점을 옮기면 이 함수가 끝나기 전이다). 기본은 받지 않는다.
    virtual bool OnKey(const EditorViewportKey& key) noexcept {
        (void)key;
        return false;
    }

    // 단추 누름이다(다른 단추가 눌려 있지 않을 때만 온다 — pointer.button이 왼쪽·오른쪽·가운데).
    // 받으면 참이고, 그 단추를 뗄 때까지 다른 단추는 OnOtherButtonDown으로만 알린다.
    virtual bool OnPress(const EditorViewportPointer& pointer) noexcept = 0;
    // 받은 누름의 끌기다.
    virtual void OnDrag(const EditorViewportPointer& pointer) noexcept = 0;
    // 받은 누름의 뗌이다.
    virtual void OnRelease(const EditorViewportPointer& pointer) noexcept = 0;
    // 받은 누름이 뗌 없이 끝났다(capture·초점을 잃음 — 지금 값으로 끝낸다). OnPress 안에서 초점을
    // 옮기면 OnPress가 끝나기 전에 불린다.
    virtual void OnPressLost() noexcept = 0;
    // 받은 누름 중에 다른 단추가 눌렸다. 그 단추는 카메라도 모르고, 받은 누름은 그대로 이어진다.
    // 기본은 아무 일도 없다.
    virtual void OnOtherButtonDown(EditorViewportButton button) noexcept {
        (void)button;
    }
    // 휠이다(51장 51.5절 — 카메라보다 먼저). notches는 칸 수이고 위로 굴리면 양수다. 받으면 참이고
    // 카메라는 움직이지 않는다. 카메라나 사각형을 끄는 중에는 오지 않는다. 받은 누름 중에도 오며,
    // 그때는 받지 않아도 카메라에 가지 않는다. 기본은 받지 않는다.
    virtual bool OnWheel(const EditorViewportPointer& pointer, float notches) noexcept {
        (void)pointer;
        (void)notches;
        return false;
    }
    // 단추 없이 움직인 자리다. 빈 값이면 포인터가 viewport를 떠났다.
    virtual void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept = 0;
    // 클릭이다(42.9절 2). OnPress가 받은 누름은 클릭이 아니다. 기본은 아무 일도 없다.
    virtual void OnClick(const EditorViewportClick& click) noexcept {
        (void)click;
    }

    // pointer 자리의 커서 모양이다(빈 값이면 기본). 카메라나 사각형을 끄는 중에는 묻지
    // 않는다. 받은 누름 중에는 묻는다(pointer.button은 뜻이 없다).
    virtual Optional<input::MouseCursor>
    Cursor(const EditorViewportPointer& pointer) const noexcept {
        (void)pointer;
        return {};
    }

    // 이 화면의 gizmo 모드다(51.4절). gizmo가 없는 처리기는 빈 값이다.
    virtual Optional<EditorViewportGizmoMode> GizmoMode() const noexcept {
        return {};
    }

    // 사각형 선택이다(42.9절 2 — 원근 Ctrl+Alt 왼쪽 끌기, 직교 왼쪽 끌기). 기본은 아무 일도 없다.
    virtual void OnMarquee(const EditorViewportMarquee& marquee) noexcept {
        (void)marquee;
    }

    // viewport 요소가 키보드 초점을 잃었다(받은 누름이 있었으면 OnPressLost가 먼저 온다). 눌린 키를
    // 스스로 기억하는 처리기가 여기서 잊는다 — 뗌이 오지 않는다. 기본은 아무 일도 없다.
    virtual void OnViewFocusLost() noexcept {
    }
};

} // namespace rocks::editor
