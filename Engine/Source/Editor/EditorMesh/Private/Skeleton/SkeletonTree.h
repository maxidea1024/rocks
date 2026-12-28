#pragma once

#include "../PendingRowRename.h"
#include "SkeletonItemRef.h"
#include "SkeletonTreeFilter.h"
#include "SkeletonTreeKeys.h"
#include "SkeletonViewOptions.h"

#include <Animation/BoneBlendProfile.h>
#include <Animation/Skeleton.h>
#include <Base/Types.h>
#include <Core/Containers/HashSet.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiCore/DragOverReply.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

struct DragEvent;
class HeaderRow;
class MenuAnchor;
class MenuBuilder;
class TextShaper;
class TreeView;
enum class SelectionCause : uint8;

} // namespace rocks::ui

namespace rocks::editor {

enum class BoneReductionTarget : uint8;

class SkeletonBlendHeader;
class SkeletonBoneReduction;
class SkeletonCommands;
class SkeletonEditing;
class SkeletonState;
class SkeletonTreeRow;

inline constexpr float SkeletonTreeRowHeight = 22.0f;
// 머리글 줄의 열 번호다.
inline constexpr usize SkeletonNameColumn = 0;
inline constexpr usize SkeletonRetargetColumn = 1;
inline constexpr usize SkeletonBlendColumn = 2;

// 스킨 메시 창의 본·가상 본·소켓 트리와 그 머리글 줄이다(Docs/Design/MeshEditor 17.4절). 거르기와
// 펼침을 갖고, 고른 것은 SkeletonState의 것을 보인다. 소켓과 가상 본의 이름 바꾸기·메뉴·키와 소켓의
// 끌어 놓기도 받는다(17.7·17.9절). 소유 스레드 전용이다.
//
// 펼침: 처음에는 모두 펼친다. 찾는 글이 있는 동안에는 언제나 모두 펼치고, 글을 비우면 사용자가 접어
// 둔 것이 다시 접힌다.
//
// 이름 고치기: 모델이 바뀌면 행을 다시 묶으므로 고치던 글은 버린다.
//
// 사용 예:
//   auto tree = SharedPtr<SkeletonTree>::TryMake(
//       allocator, allocator, SkeletonTree::Args{.state = state, .options = options,
//                                                .editing = editing, .commands = commands,
//                                                .shaper = shaper, .platform = platform});
//   if (auto ready = tree.Value()->Initialize(); !ready) { return ready; }
//   tree.Value()->SetSearchText("arm");
class SkeletonTree final : public ui::Element, private ui::TableRowSource {
    ROCKS_UI_ELEMENT(SkeletonTree, ui::Element)

public:
    struct Args {
        SharedPtr<SkeletonState> state{};
        SharedPtr<SkeletonViewOptions> options{};
        SharedPtr<SkeletonEditing> editing{};
        SharedPtr<SkeletonCommands> commands{};
        // 없으면 문맥 메뉴에 LOD Bone Reduction 묶음이 없다.
        SharedPtr<SkeletonBoneReduction> reduction{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 찾는 칸을 비우고 SetSearchText({})를 부른다. 없으면 트리만 비운다.
        Delegate<void()> clearSearch{};
    };

    SkeletonTree(Allocator& allocator, Args&& args) noexcept;
    ~SkeletonTree() noexcept override;

    // 트리를 만들고 상태를 듣는다. 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·
    // 구독의 오류.
    Result<void> Initialize() noexcept;
    // 상태와 편집을 그만 듣고 고치던 이름을 버린다. 요소가 더 살아 있어도 된다.
    void Disconnect() noexcept;

    // 이름에 든 글로 거른다. 오류: 할당 실패(그대로다).
    Result<void> SetSearchText(StringView text) noexcept;
    void SetBoneFilter(SkeletonBoneFilter filter) noexcept;
    // 보기 옵션을 뒤집고 트리를 맞춘다. 실패는 옵션이 Warning으로 남긴다.
    void ToggleOption(SkeletonViewFlag flag) noexcept;

    // "Translation Retargeting" 열을 보인다(17.9절 MX9e2). 저장하지 않는다. Initialize 뒤에 부른다.
    void SetRetargetingShown(bool shown) noexcept;
    bool IsRetargetingShown() const noexcept;
    // 본 bone의 방식을 바꾼다. 실패는 편집이 알린다.
    void SetRetargetMode(Name bone, BoneTranslationRetarget mode) noexcept;

    // 고칠 블렌드 프로필을 고르고 "Blend Profile" 열을 보인다(17.9절 MX9e3). 빈 이름이면 고르기를
    // 풀고 열은 그대로 둔다. 저장하지 않는다. Initialize 뒤에 부른다.
    void PickBlendProfile(Name profile) noexcept;
    // 고른 프로필이다. 고르지 않았거나 그 이름의 프로필이 없어졌으면 null이다. 다음 모델까지
    // 유효하다.
    const BoneBlendProfile* PickedBlendProfile() const noexcept;
    bool IsBlendColumnShown() const noexcept;
    // 고르기를 풀고 머리글에 새 프로필의 이름 칸을 연다. 스켈레톤을 고칠 수 없으면 아무것도 하지
    // 않는다.
    void BeginCreateBlendProfile(BoneBlendProfileMode mode) noexcept;
    // 머리글에 고른 프로필의 이름 칸을 연다.
    void BeginRenameBlendProfile() noexcept;
    // 본이나 가상 본 하나의 값을 바꾼다. 실패는 편집이 알린다.
    bool SetBlendScale(Name profile, const SkeletonItemRef& joint, float scale,
                       bool dragged) noexcept;
    // 프로필을 고르고 고치고 만드는 항목들을 더한다. 메뉴는 이 요소가 사는 동안만 연다. 오류:
    // 이름 풀·할당의 오류.
    Result<void> FillBlendMenu(ui::MenuBuilder& menu) noexcept;
    // 새 프로필을 만드는 두 항목을 더한다.
    void AddNewBlendProfiles(ui::MenuBuilder& menu) noexcept;

    StringView SearchText() const noexcept {
        return searchText_.View();
    }

    SkeletonBoneFilter BoneFilter() const noexcept {
        return boneFilter_;
    }

    // 고른 본과 가상 본의 이름을 줄마다 하나씩 클립보드에 쓴다. 실패는 Warning으로 남긴다.
    void CopyBoneNames() noexcept;
    bool CanCopyBoneNames() const noexcept;

    // "Add Virtual Bone" 하위 메뉴를 더한다. 본을 고르면 anchor의 메뉴를 닫고 고른 본들에 가상 본을
    // 더한다. 메뉴는 이 요소가 사는 동안만 연다.
    void AddVirtualBoneMenu(ui::MenuBuilder& menu,
                            const SharedPtr<ui::MenuAnchor>& anchor) noexcept;

    // 소켓이나 가상 본의 이름 칸을 user가 고치게 연다. 찾는 글에 걸러졌으면 글을 비우고, 접힌
    // 부모를 펼친다. 소켓 거르기로 보이지 않으면 Warning을 남긴다.
    void BeginRename(const SkeletonItemRef& renamed, uint32 user) noexcept;
    // 이름을 고치는 행이나 머리글이 있는지다.
    bool IsEditingName() const noexcept;

    // 행이 부른다. key는 행의 항목이다.
    ui::DragOverReply DragOverRow(uint64 key, const ui::DragEvent& event) noexcept;
    bool DropOnRow(uint64 key, const ui::DragEvent& event) noexcept;
    void LeaveRow(const ui::DragEvent& event) noexcept;

    SkeletonEditing& Editing() const noexcept {
        return *args_.editing;
    }

    const ui::Platform& PlatformServices() const noexcept {
        return args_.platform;
    }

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

    // 행이 칸의 자리를 읽는 머리글 줄이다(Initialize 전이면 null).
    ui::HeaderRow* Header() const noexcept {
        return header_.Get();
    }

    // 시험이 보는 목록과 메뉴, 프로필의 머리글이다.
    SkeletonBlendHeader* BlendHeader() const noexcept {
        return blendHeader_.Get();
    }

    ui::TreeView* List() const noexcept {
        return tree_.Get();
    }

    ui::MenuAnchor* ContextMenu() const noexcept {
        return contextMenu_.Get();
    }

    // 항목을 보이는 행이다(화면에 없으면 null).
    SkeletonTreeRow* FindRow(uint32 item) const noexcept;

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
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

    Result<void> BuildHeader() noexcept;
    // 열의 폭이나 보이기가 바뀌었다. 보이는 행의 칸을 맞춘다.
    void HandleColumnsChanged() noexcept;
    Result<void> BuildContextMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;
    Result<void> FillVirtualBoneMenu(ui::MenuBuilder& menu,
                                     const WeakPtr<ui::MenuAnchor>& anchor) noexcept;
    // 고른 본과 자손의 retargeting 방식을 바꾸는 항목들이다.
    void AddRetargetMenu(ui::MenuBuilder& menu) noexcept;
    // LOD에서 본을 빼는 항목들이다(19.8절).
    void AddBoneReductionMenu(ui::MenuBuilder& menu) noexcept;
    void AddBoneReductionSubMenu(ui::MenuBuilder& menu, BoneReductionTarget target) noexcept;
    Result<void> AddBlendColumn(ui::HeaderRow& row) noexcept;
    void ShowBlendColumn() noexcept;
    // 머리글에 고른 프로필의 이름을 보인다.
    void SyncBlendHeader() noexcept;
    void BeginBlendName() noexcept;
    void HandleBlendNamed(StringView text) noexcept;
    void DeleteBlendProfile() noexcept;
    Result<SharedPtr<ui::Element>> MakeBlendMenu() noexcept;
    Result<void> AddBlendProfiles(ui::MenuBuilder& menu, BoneBlendProfileMode mode) noexcept;
    // 고른 본의 값을 자손에 쓰는 항목이다. 프로필을 골랐고 본 하나를 골랐을 때 있다.
    void AddRecursiveBlend(ui::MenuBuilder& menu) noexcept;
    // 고른 소켓 하나를 다른 에셋으로 옮기는 명령이다.
    void AddSocketPlaceCommand(ui::MenuBuilder& menu) const noexcept;
    ui::PointerReply BeginDrag(uint64 key) noexcept;
    void HandleDoubleClicked(uint64 key) noexcept;
    // 편집이 고른 것이 찾는 글에 걸러졌으면 글을 비워 보이게 한다.
    void HandleEditPicked() noexcept;
    void ClearSearch() noexcept;
    void CancelEditing() noexcept;
    void CancelBlendCells() noexcept;
    // 값 칸에 글을 치는 중인지다.
    bool IsTypingBlend() const noexcept;

    // 프로필만 바뀌었으면 머리글과 값 칸만 맞춘다. 행을 다시 만들면 초점과 capture를 잃어, 이어서
    // 누른 화살표 키나 다른 칸의 누름이 사라진다.
    void HandleModelChanged() noexcept;
    void SyncBlendCells() noexcept;
    // 고른 프로필이 없어졌으면 기다리는 이름 칸과 고치던 값을 버린다.
    void DropMissingBlendProfile() noexcept;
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
    // 항목 하나가 보이게 부모를 펼치고 스크롤한다.
    void RevealItem(uint32 item) noexcept;
    void OpenParents(uint32 item) noexcept;
    void ScrollTo(uint32 item) noexcept;
    void HandleTreeSelectionChanged(ui::SelectionCause cause) noexcept;
    // 고른 것 가운데 행이 없는 것을 out에 더한다. 오류: 할당 실패.
    Result<void> AppendHiddenPicks(Array<SkeletonItemRef>& out) const noexcept;
    bool IsControlHeld() const noexcept;

    Allocator& allocator_;
    Args args_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::MenuAnchor> contextMenu_;
    SkeletonTreeFilter filter_;
    SkeletonTreeKeys keys_;
    // 찾지 않는 동안 사용자가 접은 항목의 키다.
    HashSet<uint64> collapsed_;
    String searchText_;
    SkeletonBoneFilter boneFilter_ = SkeletonBoneFilter::All;
    PendingRowRename rename_;
    // rename_이 여는 항목이다.
    SkeletonItemRef renaming_{};
    SharedPtr<SkeletonBlendHeader> blendHeader_;
    // 머리글의 이름 칸을 연다.
    PendingRowRename blendRename_;
    // 고른 프로필의 이름이다. 실행 취소로 프로필이 없어져도 간직한다.
    Name blendProfile_{};
    // 행을 맞춘 때의 SkeletonState::ItemsRevision이다.
    uint64 itemsRevision_ = 0;
    // 만드는 중인 프로필의 방식이다.
    BoneBlendProfileMode newBlendMode_ = BoneBlendProfileMode::TimeFactor;
    // 코드가 트리를 고치는 중이다(트리의 알림을 사용자의 것으로 보지 않는다).
    bool syncing_ = false;
    // 트리에서 고른 것을 상태에 넣는 중이다.
    bool picking_ = false;
};

} // namespace rocks::editor
