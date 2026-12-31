#pragma once

#include "AnimationPreviewPanel.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class StackPanel;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonTreeBar;
class SkeletonTreeView;

// 애니메이션 창들의 Skeleton Tree 탭의 내용이다(Docs/Design/AnimationGraph 23.8.2절): 찾기와 거르기
// 줄, 화면에 보이는 캐릭터의 본과 소켓, 보일 것이 없을 때의 글. 읽고 고르기만 한다. 고른 것은
// viewport와 함께 쓴다. UI 스레드 전용이다.
//
// 사용 예:
//   auto tree = SharedPtr<AnimationSkeletonTreePanel>::TryMake(allocator, allocator);
//   (void)tree.Value()->Initialize({.preview = panel, .shaper = shaper, .platform = platform});
//   tree.Value()->Release();   // panel->Release() 전
class AnimationSkeletonTreePanel final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationSkeletonTreePanel, ui::Element)

public:
    struct Args {
        // Build를 마친 미리 보기다.
        SharedPtr<AnimationPreviewPanel> preview{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
    };

    explicit AnimationSkeletonTreePanel(Allocator& allocator) noexcept;
    ~AnimationSkeletonTreePanel() noexcept override;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 할당과 화면 부품의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 뼈대를 그만 듣는다. 요소는 탭이 더 쥘 수 있다. 여러 번 불러도 된다.
    void Release() noexcept;

    SkeletonTreeView* Tree() const noexcept;
    SkeletonTreeBar* Bar() const noexcept;
    // 가운데의 글이다. 목록이 있으면 접혀 있다.
    ui::TextLabel* Hint() const noexcept;

    // 안내 글이나 빈 곳을 눌러도 캔버스와 격자가 초점을 잃게 한다. 그래야 Delete 같은 키가 거기서
    // 고른 것에 닿지 않는다.
    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildTree() noexcept;
    Result<void> BuildBar() noexcept;
    Result<void> BuildColumn() noexcept;
    Result<void> BuildHint() noexcept;
    void ShowHint() noexcept;

    Allocator& allocator_;
    Args args_{};
    SharedPtr<SkeletonTreeView> tree_;
    SharedPtr<SkeletonTreeBar> bar_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::TextLabel> hint_;
    DelegateHandle modelChanged_{};
};

} // namespace rocks::editor
