#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;
struct KeyEvent;
class MenuBuilder;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class IkRigActions;
class IkRigAddTask;
class IkRigEdits;
class IkRigState;

// Hierarchy 탭의 명령을 셋에 더한다. 글은 UE FIKRigSkeletonCommands의 것이다. 오류: 셋의 오류.
Result<void> DefineIkRigHierarchyCommands(ui::CommandSet& set, const Text& category) noexcept;

// Hierarchy 탭의 명령이다(Docs/Design/IkRig 6.10절 — UE SIKRigHierarchy): 트리의 키, 오른쪽 단추
// 메뉴, 위의 + 단추가 함께 쓴다. 메뉴 항목이 창보다 오래 남을 수 있어 약하게 가리킨다. UI 스레드
// 전용이다.
//
// 사용 예:
//   auto commands = SharedPtr<IkRigHierarchyCommands>::TryMake(allocator, allocator);
//   (void)commands.Value()->Start({.state = &state, .edits = &edits, .actions = actions,
//                                  .add = &add, .set = set, .bindings = &bindings,
//                                  .beginRename = ...});
//   if (commands.Value()->ProcessKey(key)) { return ui::KeyReply::Handled(); }
class IkRigHierarchyCommands final : public EnableSharedFromThis<IkRigHierarchyCommands> {
public:
    // 포인터는 Release까지 산다. bindings는 이 객체보다 오래 산다.
    struct StartArgs {
        IkRigState* state = nullptr;
        IkRigEdits* edits = nullptr;
        SharedPtr<IkRigActions> actions{};
        IkRigAddTask* add = nullptr;
        // IK Rig 편집기의 명령 셋이다. 부모는 공용 편집 셋이다. 부모가 없으면 지우기와 이름
        // 바꾸기의 키가 없다.
        SharedPtr<ui::CommandSet> set{};
        const ui::BindingManager* bindings = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        // 목표의 이름 칸을 연다.
        Delegate<void(Name goal, uint32 user)> beginRename{};
    };

    explicit IkRigHierarchyCommands(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    IkRigHierarchyCommands(const IkRigHierarchyCommands&) = delete;
    IkRigHierarchyCommands& operator=(const IkRigHierarchyCommands&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 셋에 없는 명령 NotFound, 할당 실패.
    Result<void> Start(StartArgs&& args) noexcept;
    // 그 뒤에는 모든 명령이 꺼진다.
    void Release() noexcept;

    bool CanRun(Guid command) const noexcept;
    // 꺼진 명령이면 아무 일도 하지 않는다. 실패는 편집이 알린다.
    void Run(Guid command) noexcept;
    // 키가 켜진 명령의 단축키이면 부르고 참이다.
    bool ProcessKey(const ui::KeyEvent& key) noexcept;
    // 오른쪽 단추와 + 단추의 메뉴를 채운다.
    void FillMenu(ui::MenuBuilder& menu) const noexcept;

    // 미리 보기 메시의 본을 다시 읽는다.
    void RefreshMesh() noexcept;

private:
    Result<void> Map(ui::CommandList& list, Span<const Guid> commands) noexcept;
    // 고른 것이 없다는 글을 가운데에 더한다.
    Result<void> AddNothingSelected(ui::MenuBuilder& menu) const noexcept;
    bool HasOnlyBones() const noexcept;
    // 고른 목표와 솔버 가운데 이을(풀) 것이 있는지다.
    bool CanLink(bool isConnected) const noexcept;
    bool CanSetBone(bool isStart) const noexcept;
    bool CanEditBoneSettings(bool hasSettings) const noexcept;
    bool CanExclude(bool isExcluded) const noexcept;
    void RunSolverEdit(Guid command) noexcept;
    // 세부 창이 고른 항목을 보이게 한다.
    void ShowItems() noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    SharedPtr<ui::CommandList> rig_;
    // 공용 편집 명령의 목록이다. 부모 셋이 없으면 null이다.
    SharedPtr<ui::CommandList> generic_;
    // 키를 누른 사용자다. 이름 칸의 초점에 쓴다.
    uint32 user_ = 0;
};

} // namespace rocks::editor
