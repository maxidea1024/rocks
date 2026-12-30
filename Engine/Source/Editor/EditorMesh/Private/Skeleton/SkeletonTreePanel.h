#pragma once

#include "SkeletonTreeFilter.h"
#include "SkeletonViewOptions.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ActionButton;
class MenuBuilder;
class SearchBox;
class StackPanel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonBoneReduction;
class SkeletonCommands;
class SkeletonEditing;
class SkeletonState;
class SkeletonTree;

// Skeleton 탭의 내용이다(Docs/Design/MeshEditor 17.4절): 더하기 단추, 찾기 칸, 거르기 단추가
// 있는 윗줄과 그 아래 트리다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto panel = SharedPtr<SkeletonTreePanel>::TryMake(allocator, allocator);
//   auto ready = panel.Value()->Initialize({.state = state, .options = options,
//                                           .editing = editing, .commands = commands,
//                                           .shaper = shaper, .platform = platform});
class SkeletonTreePanel final : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletonTreePanel, ui::Element)

public:
    struct Args {
        SharedPtr<SkeletonState> state{};
        SharedPtr<SkeletonViewOptions> options{};
        SharedPtr<SkeletonEditing> editing{};
        SharedPtr<SkeletonCommands> commands{};
        // 없어도 된다(SkeletonTree::Args::reduction).
        SharedPtr<SkeletonBoneReduction> reduction{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
    };

    explicit SkeletonTreePanel(Allocator& allocator) noexcept;
    ~SkeletonTreePanel() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑·구독의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 상태를 그만 듣는다. 요소가 더 살아 있어도 된다.
    void Disconnect() noexcept;

    SkeletonTree* Tree() const noexcept;
    ui::SearchBox* Search() const noexcept;
    ui::ActionButton* FilterButton() const noexcept;
    ui::ActionButton* NewButton() const noexcept;

    // 더하기 메뉴다(더하기 단추가 연다).
    Result<SharedPtr<ui::Element>> MakeNewMenu() noexcept;
    // 거르기 메뉴다(단추가 연다).
    Result<SharedPtr<ui::Element>> MakeFilterMenu() noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildTop(ui::StackPanel& top) noexcept;
    Result<void> BuildNewButton() noexcept;
    Result<void> BuildSearch() noexcept;
    Result<void> BuildFilterButton() noexcept;
    void ClearSearch() noexcept;
    Result<void> SyncToolTip() noexcept;
    void HandleFilterChanged() noexcept;

    void AddOption(ui::MenuBuilder& menu, SkeletonViewFlag flag) noexcept;
    void AddBoneFilter(ui::MenuBuilder& menu, SkeletonBoneFilter filter) noexcept;
    void AddSocketFilter(ui::MenuBuilder& menu, SkeletonSocketFilter filter) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_{};
    SharedPtr<SkeletonCommands> commands_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::ActionButton> new_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::ActionButton> button_;
    SharedPtr<SkeletonTree> tree_;
};

} // namespace rocks::editor
