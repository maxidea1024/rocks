#pragma once

#include "SkeletonTreeFilter.h"
#include "SkeletonTreeKeys.h"
#include "SkeletonViewOptions.h"

#include <Base/Types.h>
#include <Core/Containers/HashSet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class MenuAnchor;
class TextShaper;
class TreeView;
enum class SelectionCause : uint8;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonState;
class SkeletonTreeRow;

inline constexpr float SkeletonTreeRowHeight = 22.0f;

// 스킨 메시 창의 본·가상 본·소켓 트리다(Docs/Design/MeshEditor 17.4절). 거르기와 펼침을 갖고, 고른
// 것은 SkeletonState의 것을 보인다. 소유 스레드 전용이다.
//
// 펼침: 처음에는 모두 펼친다. 찾는 글이 있는 동안에는 언제나 모두 펼치고, 글을 비우면 사용자가 접어
// 둔 것이 다시 접힌다.
//
// 사용 예:
//   auto tree = SharedPtr<SkeletonTree>::TryMake(
//       allocator, allocator, SkeletonTree::Args{.state = state, .options = options,
//                                                .shaper = shaper, .platform = platform});
//   if (auto ready = tree.Value()->Initialize(); !ready) { return ready; }
//   tree.Value()->SetSearchText("arm");
class SkeletonTree final : public ui::Element, private ui::TableRowSource {
    ROCKS_UI_ELEMENT(SkeletonTree, ui::Element)

public:
    struct Args {
        SharedPtr<SkeletonState> state{};
        SharedPtr<SkeletonViewOptions> options{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
    };

    SkeletonTree(Allocator& allocator, Args&& args) noexcept;
    ~SkeletonTree() noexcept override;

    // 트리를 만들고 상태를 듣는다. 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·
    // 구독의 오류.
    Result<void> Initialize() noexcept;
    // 상태를 그만 듣는다. 요소가 더 살아 있어도 된다.
    void Disconnect() noexcept;

    // 이름에 든 글로 거른다. 오류: 할당 실패(그대로다).
    Result<void> SetSearchText(StringView text) noexcept;
    void SetBoneFilter(SkeletonBoneFilter filter) noexcept;
    void SetSocketFilter(SkeletonSocketFilter filter) noexcept;
    // 보기 옵션을 뒤집고 트리를 맞춘다. 실패는 옵션이 Warning으로 남긴다.
    void ToggleOption(SkeletonViewFlag flag) noexcept;

    StringView SearchText() const noexcept {
        return searchText_.View();
    }

    SkeletonBoneFilter BoneFilter() const noexcept {
        return boneFilter_;
    }

    SkeletonSocketFilter SocketFilter() const noexcept {
        return socketFilter_;
    }

    // 고른 본과 가상 본의 이름을 줄마다 하나씩 클립보드에 쓴다. 실패는 Warning으로 남긴다.
    void CopyBoneNames() noexcept;
    bool CanCopyBoneNames() const noexcept;

    SkeletonState& State() const noexcept {
        return *args_.state;
    }

    const SkeletonViewOptions& Options() const noexcept {
        return *args_.options;
    }

    const SkeletonTreeFilter& Filter() const noexcept {
        return filter_;
    }

    const SkeletonTreeKeys& Keys() const noexcept {
        return keys_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return args_.shaper;
    }

    // 시험이 보는 목록과 메뉴다.
    ui::TreeView* List() const noexcept {
        return tree_.Get();
    }

    ui::MenuAnchor* ContextMenu() const noexcept {
        return contextMenu_.Get();
    }

    // 항목을 보이는 행이다(화면에 없으면 null).
    SkeletonTreeRow* FindRow(uint32 item) const noexcept;

    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // TableRowSource다. 키는 SkeletonTreeKeys의 것이다.
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

    Result<void> BuildContextMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;

    // 모델과 거르기에 행을 맞춘다.
    void Sync() noexcept;
    // 거르기를 다시 한다. 할당 실패면 행이 없다.
    Result<void> Collect() noexcept;
    // 찾는 중이면 모두, 아니면 사용자가 접은 것을 뺀 모두를 펼친다.
    void ApplyExpansion() noexcept;
    bool IsSearching() const noexcept;
    void HandleExpansionChanged(uint64 key, bool expanded) noexcept;

    // 상태의 고른 것을 트리에 보인다.
    void ShowPicked() noexcept;
    bool TreeShowsPicked() const noexcept;
    // 다른 곳에서 고른 것이 보이게 부모를 펼치고 스크롤한다.
    void HandlePicked() noexcept;
    void RevealPicked() noexcept;
    void HandleTreeSelectionChanged(ui::SelectionCause cause) noexcept;
    // 고른 것 가운데 행이 없는 것을 out에 더한다. 오류: 할당 실패.
    Result<void> AppendHiddenPicks(Array<SkeletonItemRef>& out) const noexcept;
    bool IsControlHeld() const noexcept;

    Allocator& allocator_;
    Args args_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::MenuAnchor> contextMenu_;
    SkeletonTreeFilter filter_;
    SkeletonTreeKeys keys_;
    // 찾지 않는 동안 사용자가 접은 항목의 키다.
    HashSet<uint64> collapsed_;
    String searchText_;
    SkeletonBoneFilter boneFilter_ = SkeletonBoneFilter::All;
    SkeletonSocketFilter socketFilter_ = SkeletonSocketFilter::Active;
    // 코드가 트리를 고치는 중이다(트리의 알림을 사용자의 것으로 보지 않는다).
    bool syncing_ = false;
    // 트리에서 고른 것을 상태에 넣는 중이다.
    bool picking_ = false;
};

} // namespace rocks::editor
