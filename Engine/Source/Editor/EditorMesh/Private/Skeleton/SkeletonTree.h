#pragma once

#include "SkeletonViewOptions.h"

#include <Animation/BoneBlendProfile.h>
#include <Animation/Skeleton.h>
#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Lists/PendingRowRename.h>
#include <SkeletonView/SkeletonItemRef.h>
#include <SkeletonView/SkeletonTreeView.h>
#include <UiCore/DragOverReply.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

struct DragEvent;
class HeaderRow;
class MenuAnchor;
class MenuBuilder;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

enum class BoneReductionTarget : uint8;

class SkeletonBlendHeader;
class SkeletonBoneReduction;
class SkeletonCommands;
class SkeletonEditing;
class SkeletonState;
class SkeletonTreeRow;

// 머리글 줄에서 이름(SkeletonNameColumn) 뒤에 오는 열의 번호다.
inline constexpr usize SkeletonRetargetColumn = 1;
inline constexpr usize SkeletonBlendColumn = 2;

// 스킨 메시 창의 본·가상 본·소켓 트리다(Docs/Design/MeshEditor 17.4절). 읽고 고르는 트리에 소켓과
// 가상 본의 이름 바꾸기, 메뉴와 키, 소켓의 끌어 놓기(17.7·17.9절), retargeting과 블렌드 프로필의
// 열을 더한다. 소유 스레드 전용이다.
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
class SkeletonTree final : public SkeletonTreeView {
    ROCKS_UI_ELEMENT(SkeletonTree, SkeletonTreeView)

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
    void Disconnect() noexcept override;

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

    SkeletonState& State() const noexcept {
        return *args_.state;
    }

    const SkeletonViewOptions& Options() const noexcept {
        return *args_.options;
    }

    // 시험이 보는 프로필의 머리글이다.
    SkeletonBlendHeader* BlendHeader() const noexcept {
        return blendHeader_.Get();
    }

    // 항목을 보이는 행이다(화면에 없으면 null).
    SkeletonTreeRow* FindRow(uint32 item) const noexcept;

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

protected:
    Result<void> AddColumns(ui::HeaderRow& row) noexcept override;
    Result<SharedPtr<SkeletonTreeRowView>> MakeRow(Allocator& allocator) noexcept override;
    void FillContextMenu(ui::MenuBuilder& menu) noexcept override;
    // 고른 것이 없어도 붙여넣기가 있다.
    bool HasContextMenu() const noexcept override;
    void PrepareRows() noexcept override;
    // 프로필만 바뀌었으면 머리글과 값 칸만 맞춘다. 행을 다시 만들면 초점과 capture를 잃어, 이어서
    // 누른 화살표 키나 다른 칸의 누름이 사라진다.
    void HandleProfilesChanged() noexcept override;

private:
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

    void SyncBlendCells() noexcept;
    // 고른 프로필이 없어졌으면 기다리는 이름 칸과 고치던 값을 버린다.
    void DropMissingBlendProfile() noexcept;

    Allocator& allocator_;
    Args args_;
    PendingRowRename rename_;
    // rename_이 여는 항목이다.
    SkeletonItemRef renaming_{};
    SharedPtr<SkeletonBlendHeader> blendHeader_;
    // 머리글의 이름 칸을 연다.
    PendingRowRename blendRename_;
    // 고른 프로필의 이름이다. 실행 취소로 프로필이 없어져도 간직한다.
    Name blendProfile_{};
    // 만드는 중인 프로필의 방식이다.
    BoneBlendProfileMode newBlendMode_ = BoneBlendProfileMode::TimeFactor;
};

} // namespace rocks::editor
