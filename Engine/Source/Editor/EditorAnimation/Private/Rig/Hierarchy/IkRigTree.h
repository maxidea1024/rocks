#pragma once

#include "IkRigTreeFilter.h"

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Lists/PendingRowRename.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <SkeletonView/SkeletonTreeView.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class IkRigEdits;
class IkRigHierarchyCommands;
class IkRigState;
class IkRigTreeRow;
class IkRigTreeSource;

// 열 머리의 열 차례다.
inline constexpr usize IkRigTreeChainColumn = 1;

// Hierarchy 탭의 트리다(Docs/Design/IkRig 6.10절 — UE SIKRigHierarchy): 본과, 그 아래의 목표와
// 설정. 거르기, 목표의 이름 바꾸기, 목표를 본에 끌어 놓기를 더한다. 고른 것은 IkRigTreeSource가
// 창과 맞춘다. UI 스레드 전용이다.
//
// 사용 예(탭의 내용):
//   auto tree = SharedPtr<IkRigTree>::TryMake(allocator, allocator);
//   (void)tree.Value()->Start({.state = &state, .edits = &edits, .source = source,
//                              .commands = commands, .shaper = shaper, .platform = platform});
//   tree.Value()->Update();   // 프레임마다, IkRigState::Update 뒤
class IkRigTree final : public SkeletonTreeView {
    ROCKS_UI_ELEMENT(IkRigTree, SkeletonTreeView)

public:
    struct StartArgs {
        // state와 edits는 Release까지 산다.
        IkRigState* state = nullptr;
        IkRigEdits* edits = nullptr;
        SharedPtr<IkRigTreeSource> source{};
        // 트리에 초점이 있을 때의 키와 오른쪽 단추 메뉴다. 비우면 둘 다 없다.
        SharedPtr<IkRigHierarchyCommands> commands{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 트리가 찾는 글을 지울 때 찾는 칸도 비운다. 비워도 된다.
        Delegate<void()> clearSearch{};
    };

    explicit IkRigTree(Allocator& allocator) noexcept;
    ~IkRigTree() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당과 글자의 오류.
    Result<void> Start(StartArgs&& args) noexcept;
    // 그 뒤에는 마지막 행이 남고 아무 일도 하지 않는다.
    void Release() noexcept;
    void Disconnect() noexcept override;
    // rig나 고른 것이 바뀌었으면 행을 맞춘다.
    void Update() noexcept;

    void SetTreeFilter(const IkRigTreeFilter& filter) noexcept;
    const IkRigTreeFilter& TreeFilter() const noexcept {
        return shown_;
    }

    // user가 목표의 이름을 고치게 칸을 연다. 숨어 있으면 찾는 글과 종류의 거르기를 푼다.
    void BeginRename(Name goal, uint32 user = 0) noexcept;

    // ---- 행이 부른다 ----

    // Release 뒤에는 null이다.
    IkRigState* State() const noexcept {
        return start_.state;
    }

    IkRigEdits* Edits() const noexcept {
        return start_.edits;
    }

    IkRigTreeSource& Rig() const noexcept {
        return *start_.source;
    }

    bool CanEdit() const noexcept;
    // 행의 모양이 기대는 솔버다: 고른 것 가운데 첫째. 고르지 않았으면 비어 있고, 그때는 아무
    // 솔버나 본다.
    ObjectHandle ShownSolver() const noexcept;
    ui::DragOverReply DragOverRow(uint64 key, const ui::DragEvent& event) noexcept;
    bool DropOnRow(uint64 key, const ui::DragEvent& event) noexcept;
    void LeaveRow(const ui::DragEvent& event) noexcept;

    // 배치된 행이다. 없으면 null이다.
    IkRigTreeRow* FindRigRow(uint32 item) const noexcept;

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

protected:
    Result<void> AddColumns(ui::HeaderRow& row) noexcept override;
    Result<SharedPtr<SkeletonTreeRowView>> MakeRow(Allocator& allocator) noexcept override;
    void FillContextMenu(ui::MenuBuilder& menu) noexcept override;
    // 고른 것이 없어도 메뉴가 있다.
    bool HasContextMenu() const noexcept override;
    bool IsItemHidden(uint32 item) const noexcept override;
    bool IsItemFound(uint32 item, StringView text) const noexcept override;
    void PrepareRows() noexcept override;

private:
    ui::PointerReply BeginDrag(uint64 key) noexcept;
    void ToggleExpansion(uint64 key) noexcept;
    // 보이는 행의 모양을 다시 묶는다. 이름을 고치는 중인 칸은 그대로다.
    void RebindRows() noexcept;
    bool IsEditingName() const noexcept;
    void CancelEditing() noexcept;
    bool Matches(Name name, StringView text) const noexcept;
    template <class Fn>
    void ForEachRow(Fn&& fn) const noexcept;

    Allocator& allocator_;
    StartArgs start_{};
    IkRigTreeFilter shown_{};
    PendingRowRename rename_;
    Name renaming_{};
    // 마지막으로 행에 보인 솔버다.
    ObjectHandle shownSolver_{};
};

} // namespace rocks::editor
