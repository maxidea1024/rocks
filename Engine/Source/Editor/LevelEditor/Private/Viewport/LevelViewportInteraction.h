#pragma once

#include <Core/Delegate.h>
#include <EditorViewport/EditorViewportInteraction.h>

namespace rocks::editor {

// 레벨 viewport의 합성 입력 hook이다(Docs/Design/RocksStrata 42.9절 2 — viewport 슬롯이 하나라
// 둘을 묶는다). 누름·끌기·hover는 gizmo로 넘기고 클릭·사각형은 처리기(패널의 picking)로 넘긴다.
//
// 사용 예(레벨 viewport 패널):
//   interaction_ = UniquePtr<LevelViewportInteraction>::TryMake(allocator, *gizmo_);
//   interaction_->SetOnClick(...);
//   viewport_->SetInteraction(interaction_.Get());
//
// 수명: gizmo는 이 객체보다 오래 산다. 셸 UI 스레드 전용이다.
class LevelViewportInteraction final : public EditorViewportInteraction {
public:
    using ClickHandler = Delegate<void(const EditorViewportClick&)>;
    using MarqueeHandler = Delegate<void(const EditorViewportMarquee&)>;

    explicit LevelViewportInteraction(EditorViewportInteraction& gizmo) noexcept : gizmo_(gizmo) {
    }

    void SetOnClick(ClickHandler&& handler) noexcept;
    void SetOnMarquee(MarqueeHandler&& handler) noexcept;

    bool OnLeftDown(const EditorViewportPointer& pointer) noexcept override;
    void OnLeftDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnLeftUp(const EditorViewportPointer& pointer) noexcept override;
    void OnLeftLost() noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;
    void OnClick(const EditorViewportClick& click) noexcept override;
    void OnMarquee(const EditorViewportMarquee& marquee) noexcept override;

private:
    EditorViewportInteraction& gizmo_;
    ClickHandler onClick_;
    MarqueeHandler onMarquee_;
};

} // namespace rocks::editor
