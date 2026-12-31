#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <SkeletonView/SkeletonTreeFilter.h>
#include <SkeletonView/SkeletonViewFlag.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::ui {

class ActionButton;
class SearchBox;
class StackPanel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonTreeView;

// Skeleton 트리 위의 줄이다(Docs/Design/AnimationGraph 23.8.2절, MeshEditor 17.4절): 찾기 칸과
// 거르기 단추. 단추의 메뉴는 Options, Bones, Sockets 묶음이고, 메시 편집기는 앞에 자기 항목을
// 더한다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto bar = SharedPtr<SkeletonTreeBar>::TryMake(allocator, allocator);
//   auto ready = bar.Value()->Initialize(
//       {.tree = tree, .shaper = shaper, .platform = platform});
class ROCKS_SKELETONVIEW_API SkeletonTreeBar final : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletonTreeBar, ui::Element)

public:
    struct Args {
        // Initialize를 마친 트리다.
        SharedPtr<SkeletonTreeView> tree{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 선택 — 거르기 메뉴의 맨 앞과 Options 묶음의 맨 앞에 항목을 더한다.
        ui::MenuFill fillFirst{};
        ui::MenuFill fillOptions{};
    };

    explicit SkeletonTreeBar(Allocator& allocator) noexcept;
    ~SkeletonTreeBar() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑의 오류.
    Result<void> Initialize(Args&& args) noexcept;

    // 찾기 칸과 트리의 찾는 글을 비운다. 실패는 Warning으로 남긴다.
    void ClearSearch() noexcept;

    ui::SearchBox* Search() const noexcept;
    ui::ActionButton* FilterButton() const noexcept;
    // 거르기 메뉴다(단추가 연다).
    Result<SharedPtr<ui::Element>> MakeFilterMenu() noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildSearch() noexcept;
    Result<void> BuildFilterButton() noexcept;
    Result<void> BuildRow() noexcept;
    // 단추의 도움말에 지금 보이는 것을 적는다.
    Result<void> SyncToolTip() noexcept;
    void HandleFilterChanged() noexcept;

    void AddOption(ui::MenuBuilder& menu, SkeletonViewFlag flag) noexcept;
    void AddBoneFilter(ui::MenuBuilder& menu, SkeletonBoneFilter filter) noexcept;
    void AddSocketFilter(ui::MenuBuilder& menu, SkeletonSocketFilter filter) noexcept;

    Allocator& allocator_;
    Args args_{};
    SharedPtr<ui::StackPanel> row_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::ActionButton> button_;
};

} // namespace rocks::editor
