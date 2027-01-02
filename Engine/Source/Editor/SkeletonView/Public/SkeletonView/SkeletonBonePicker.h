#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <SkeletonView/SkeletonTreeFilter.h>
#include <SkeletonView/SkeletonTreeKeys.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class SearchBox;
class StackPanel;
class TextShaper;
class TreeView;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonBonePickerRow;
class SkeletonModelSource;

// 메뉴 안에서 스켈레톤의 본 하나를 고르는 판이다(Docs/Design/MeshEditor 17.9절 MX9e1 2 — UE
// SBoneTreeMenu): 제목, 찾기 칸, 본 트리. 가상 본은 보이지 않는다. 화면에 처음 놓이면 초점을 찾기
// 칸으로 옮긴다. 소유 스레드 전용이다.
//
// 사용 예(하위 메뉴를 채울 때):
//   auto picker = SharedPtr<SkeletonBonePicker>::TryMake(allocator, allocator);
//   auto ready = picker.Value()->Initialize({.source = source, .shaper = shaper,
//                                            .platform = platform, .title = Text(PickTitle),
//                                            .onPicked = ...});
//   menu.AddWidget(Text(), picker.Value());
class ROCKS_SKELETONVIEW_API SkeletonBonePicker final : public ui::Element,
                                                        private ui::TableRowSource {
    ROCKS_UI_ELEMENT(SkeletonBonePicker, ui::Element)

public:
    struct Args {
        // 본을 읽을 모델이다. 판이 사는 동안 쥔다.
        SharedPtr<SkeletonModelSource> source{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        Text title{};
        // 메시에는 있고 스켈레톤에는 없는 본도 보인다.
        bool showsMeshOnlyBones = false;
        // 본을 누르거나 고른 채 Enter를 누르면 한 번만 부른다. 부르는 동안 이 판이 없어져도 된다.
        Delegate<void(Name)> onPicked{};
    };

    explicit SkeletonBonePicker(Allocator& allocator) noexcept;
    ~SkeletonBonePicker() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑·구독의 오류.
    Result<void> Initialize(Args&& args) noexcept;

    // 이름에 든 글로 거른다. 글이 있으면 맞는 본만 깊이 없이 보인다. 오류: 할당 실패(그대로다).
    Result<void> SetSearchText(StringView text) noexcept;

    StringView SearchText() const noexcept {
        return searchText_.View();
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return args_.shaper;
    }

    // 시험이 보는 부품이다.
    ui::SearchBox* Search() const noexcept;
    ui::TreeView* List() const noexcept;
    // 이름이 name인 본의 행이다(화면에 없으면 null).
    SkeletonBonePickerRow* FindRow(StringView name) const noexcept;

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

    Result<void> BuildParts(ui::StackPanel& column) noexcept;
    // 모델과 찾는 글에 행을 맞춘다. 실패하면 행이 없고 Warning을 남긴다.
    void Sync() noexcept;
    Result<void> Collect() noexcept;
    void Pick(uint64 key) noexcept;
    void RequestFocus() noexcept;
    void FocusSearch() noexcept;

    Allocator& allocator_;
    Args args_{};
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::UiTimer> focusTimer_;
    SkeletonTreeFilter filter_;
    SkeletonTreeKeys keys_;
    String searchText_;
    bool focusRequested_ = false;
};

} // namespace rocks::editor
