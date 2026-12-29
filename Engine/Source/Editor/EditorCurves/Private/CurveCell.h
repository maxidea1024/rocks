#pragma once

#include "CurvePane.h"

#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class TextLabel;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

struct InspectorValueArgs;

// Inspector 행 안의 곡선 화면이다(Docs/Design/RocksStrata 29.8절 ST6d23 — UE
// FCurveStructCustomization의 값 칸). 곡선을 그릴 수 있으면 CurvePane을, 아니면(여러 대상, 없는
// 에셋) 글을 보인다.
//
// 수명: 셰이퍼와 Inspector 원본보다 먼저 부순다. UI 스레드 전용이다.
//
// 사용 예(값 칸 공장):
//   auto cell = SharedPtr<CurveCell>::TryMake(args.allocator, args.allocator, args.ui.shaper,
//                                             row->Binding());
//   if (auto made = cell.Value()->Initialize(args); !made) { ... }
class CurveCell final : public ui::Frame {
    ROCKS_UI_ELEMENT(CurveCell, ui::Frame)

public:
    CurveCell(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
              SharedPtr<CurveBinding> binding) noexcept;
    ~CurveCell() noexcept override;

    // 화면과 글을 만들고 행의 지금 값을 보인다. 오류: 두 번 AlreadyExists, 요소 만들기의 오류,
    // Show의 오류.
    Result<void> Initialize(const InspectorValueArgs& args) noexcept;

    // 행의 지금 값을 보인다. 값이 그대로면 화면(고른 키, 보는 범위)을 건드리지 않는다. 오류:
    // CurveBinding::Show와 같다.
    Result<void> Show(const InspectorValueArgs& args) noexcept;

    // 화면에 처음 놓일 때 외부 곡선을 따라가는 프레임 타이머를 켠다.
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

    // Initialize 뒤에만 null이 아니다.
    const SharedPtr<CurvePane>& Pane() const noexcept {
        return pane_;
    }

    const SharedPtr<ui::CurveView>& View() const noexcept {
        return pane_->View();
    }

    // 곡선 대신 보이는 글이다. 숨어 있으면 곡선을 보이는 중이다.
    const SharedPtr<ui::TextLabel>& Notice() const noexcept {
        return notice_;
    }

    // part번 곡선의 화면 번호와 소스다. part는 곡선 수보다 작아야 한다.
    ui::CurveId CurveAt(usize part) const noexcept {
        return pane_->CurveAt(part);
    }

    CurveCellSource& SourceAt(usize part) const noexcept {
        return binding_->SourceAt(part);
    }

private:
    // 곡선이나 글 가운데 하나를 보인다.
    void Follow() noexcept;
    void StartPolling() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<CurveBinding> binding_;
    DelegateHandle changed_{};
    float fontSize_ = 0;
    SharedPtr<CurvePane> pane_;
    SharedPtr<ui::TextLabel> notice_;
    // 곡선 화면은 숨으면 새 값을 묻지 않는다. 그래서 칸이 묻는다.
    SharedPtr<ui::UiTimer> poll_;
    // 지금 글이 말하는 것이다.
    CurveDisplay told_ = CurveDisplay::Multiple;
};

} // namespace rocks::editor
