#pragma once

#include "CurveBinding.h"
#include "CurvePaneState.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <ToolElements/Curves/CurveKeyRef.h>
#include <ToolElements/Editing/EditListener.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class CurveView;
class GradientEditor;
class MenuBuilder;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 커브 원천 하나의 곡선 화면과 그라데이션을 위아래로 쌓은 요소다(Docs/Design/RocksStrata 29.8절
// ST6d23 CC4). Inspector 칸과 떨어진 창이 하나씩 갖는다. 그라데이션은 색 원천에만 있다.
//
// 칸에서는 정해진 높이이고, 두 번 누르면 CurveBinding::onOpen을 부르며, 색 원천이면 오른쪽 클릭
// 메뉴로 두 화면을 켜고 끈다(마지막 하나는 끄지 못한다). 창에서는 곡선이 남은 높이를 채우고
// 그라데이션만 켜고 끈다.
//
// 수명: CurveBinding을 함께 쥔다. 끄는 중에 부수면 그 끌기를 취소한다. UI 스레드 전용이다.
//
// 사용 예:
//   auto pane = SharedPtr<CurvePane>::TryMake(allocator, allocator, shaper, platform, binding);
//   (void)pane.Value()->Initialize({.fontSize = 13, .isWindow = false});
class CurvePane final : public ui::StackPanel, private ui::EditListener {
    ROCKS_UI_ELEMENT(CurvePane, ui::StackPanel)

public:
    struct Args {
        float fontSize = 0;
        // 떨어진 창의 화면이다. 거짓이면 Inspector 칸이다.
        bool isWindow = false;
    };

    CurvePane(Allocator& allocator, SharedPtr<ui::TextShaper> shaper, ui::Platform platform,
              SharedPtr<CurveBinding> binding) noexcept;
    ~CurvePane() noexcept override;

    // 화면을 만들고 지금 곡선을 보인다. 오류: 두 번 AlreadyExists, 요소 만들기의 오류.
    Result<void> Initialize(const Args& args) noexcept;

    // Initialize 뒤에만 null이 아니다.
    const SharedPtr<ui::CurveView>& View() const noexcept {
        return view_;
    }

    // 색 원천이 아니면 null이다.
    const SharedPtr<ui::GradientEditor>& Gradient() const noexcept {
        return gradient_;
    }

    // part번 곡선의 화면 번호다. part는 곡선 수보다 작아야 한다.
    ui::CurveId CurveAt(usize part) const noexcept {
        return curves_[part];
    }

    bool ShowsCurveView() const noexcept;
    bool ShowsGradient() const noexcept;
    // 켜고 끈다. 마지막 하나를 끄거나 둘 수 없는 화면이면 하는 일이 없다.
    void ToggleCurveView() noexcept;
    void ToggleGradient() noexcept;

    ui::PointerReply OnPreviewPointerDown(const ui::PointerEvent& event) noexcept override;

private:
    void BeginEdit(const Text& label) noexcept override;
    void EndEdit(bool applied) noexcept override;

    CurvePaneState& State() const noexcept;
    Result<void> AddCurveView(float fontSize) noexcept;
    Result<void> AddGradient(float fontSize) noexcept;
    // 메뉴의 "Curve Actions" 구획이다.
    Result<void> AddMenuEntries(ui::MenuBuilder& menu) noexcept;
    bool CanToggleCurveView() const noexcept;
    bool CanToggleGradient() const noexcept;

    // 보이는 곡선이나 키가 바뀌었다.
    void Follow() noexcept;
    void ViewChanged() noexcept;
    void ApplyVisibility() noexcept;
    // 처음 보이는 범위로 둔다. 키가 있으면 키에 맞춘다.
    void ResetRange() noexcept;
    // 그라데이션의 시간을 곡선 화면이나 키에 맞춘다.
    void ApplyGradientTime() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    SharedPtr<CurveBinding> binding_;
    bool isWindow_ = false;
    // 이 화면이 되돌리기 묶음을 열었다.
    bool opened_ = false;
    DelegateHandle changed_{};
    SharedPtr<ui::CurveView> view_;
    SharedPtr<ui::Element> viewBox_;
    SharedPtr<ui::GradientEditor> gradient_;
    SharedPtr<ui::Element> gradientBox_;
    Array<ui::CurveId> curves_;
};

} // namespace rocks::editor
