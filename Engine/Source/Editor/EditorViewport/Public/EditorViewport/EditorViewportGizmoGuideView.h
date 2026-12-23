#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorViewport/EditorViewportGizmoGuide.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Frame;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 변환 gizmo 끌기 가이드를 그리는 덧층이다(Docs/Design/RocksStrata 42.8절 8 STD286). viewport 요소
// 위에 같은 geometry로 놓는다. 포인터는 지나가고, 그림은 자기 영역으로 자른다. 값 글 상자는
// 자식이다.
//
// 사용 예(레벨 viewport 패널):
//   auto made = SharedPtr<EditorViewportGizmoGuideView>::TryMake(allocator, allocator, shaper);
//   guide_ = made.Value();
//   (void)guide_->Initialize();
//   (void)TryAddChild(guide_); // viewport 다음
//   guide_->SetGuide(guide, viewport_->DpiScale());
//
// 수명: allocator는 요소보다 오래 산다. UI 스레드 전용이다.
class ROCKS_EDITORVIEWPORT_API EditorViewportGizmoGuideView final : public ui::Element {
    ROCKS_UI_ELEMENT(EditorViewportGizmoGuideView, Element)

public:
    EditorViewportGizmoGuideView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    // 값 글 상자를 짓는다. 오류: shaper가 없으면 InvalidArgument, 할당·셰이핑 실패.
    Result<void> Initialize() noexcept;

    // 보일 가이드를 바꾼다(빈 값이면 지운다). dpiScale은 논리 픽셀당 물리 픽셀이다(가이드는 물리
    // 픽셀이다). 같은 값이면 아무 일도 없고, 글은 바뀐 때만 다시 셰이핑한다. 글을 만들거나 놓지
    // 못하면 Warning을 남기고 다음에 바뀔 때까지 글 없이 그린다.
    void SetGuide(const Optional<EditorViewportGizmoGuide>& guide, float dpiScale) noexcept;

    const Optional<EditorViewportGizmoGuide>& Guide() const noexcept {
        return guide_;
    }

    // 보이는 값 글이다(없으면 빈 글 — 시험·self-check).
    StringView LabelText() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    bool IsLabelShown() const noexcept;
    // 가이드의 값 글을 레이블에 묶는다(글이 같으면 그대로).
    Result<void> BindLabel() noexcept;
    // 값 글을 이 가이드 동안 그리지 않는다(Warning).
    void DropLabel(ErrorCode error) noexcept;
    Result<void> PlaceLabel(const ui::Geometry& geometry) noexcept;
    // 물리 픽셀 → 이 요소의 로컬 좌표다.
    Vec2 ToLocal(const Vec2d& pixel) const noexcept;
    Result<void> PaintFan(ui::PaintList& list, int32 layer) const noexcept;
    Result<void> PaintOriginMark(ui::PaintList& list, int32 layer) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Frame> box_;
    SharedPtr<ui::TextLabel> label_;
    Optional<EditorViewportGizmoGuide> guide_;
    // 레이블에 묶인 글이다.
    String text_;
    float dpiScale_ = 1.0f;
    // 지금 가이드의 값 글을 만들거나 놓지 못했다.
    bool labelFailed_ = false;
};

} // namespace rocks::editor
