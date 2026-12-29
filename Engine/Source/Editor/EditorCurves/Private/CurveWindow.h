#pragma once

#include "CurvePane.h"

#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Window/ChildWindow.h>

namespace rocks::ui {

class CurveKeyFields;

} // namespace rocks::ui

namespace rocks::editor {

struct InspectorUiContext;

// 인라인 곡선을 크게 고치는 떨어진 창이다(Docs/Design/RocksStrata 29.8절 ST6d23 CC4 — UE
// FCurveStructCustomization::DestroyPopOutWindow·OnCurvePreviewDoubleClick). 위에서부터 고른 키의
// 시간·값 칸, 곡선 화면, 색 원천이면 그라데이션이다.
//
// 연 창의 되돌리기와 다시 하기만 이 창의 단축키로도 듣는다. 창을 부수면 닫힌다. UI 스레드 전용이다.
//
// 사용 예:
//   CurveWindow window(allocator, binding);
//   (void)window.Open(pane, event.position, ui);
class CurveWindow final {
public:
    CurveWindow(Allocator& allocator, SharedPtr<CurveBinding> binding) noexcept;

    CurveWindow(const CurveWindow&) = delete;
    CurveWindow& operator=(const CurveWindow&) = delete;

    // element의 창 위, 그 창의 UI 좌표 at 옆에 연다. 이미 열려 있으면 앞으로 가져온다. 오류: 요소
    // 만들기의 오류, ui::ChildWindow::Open과 같다.
    Result<void> Open(const ui::Element& element, Vec2 at, const InspectorUiContext& ui) noexcept;
    void Close() noexcept;

    bool IsOpen() const noexcept {
        return window_.IsOpen();
    }

    // 열려 있을 때만 null이 아니다.
    const SharedPtr<CurvePane>& Pane() const noexcept {
        return pane_;
    }

    const SharedPtr<ui::CurveKeyFields>& Fields() const noexcept {
        return fields_;
    }

private:
    Result<SharedPtr<ui::Element>> MakeContent(const InspectorUiContext& ui) noexcept;
    Text Title() const noexcept;
    void Forget() noexcept;

    Allocator& allocator_;
    SharedPtr<CurveBinding> binding_;
    SharedPtr<CurvePane> pane_;
    SharedPtr<ui::CurveKeyFields> fields_;
    ui::ChildWindow window_;
};

} // namespace rocks::editor
