#pragma once

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <SkeletonView/SkeletonItemRef.h>

namespace rocks::ui {

class CommandList;
class CommandSet;
struct KeyEvent;
class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class SkeletonBonePose;
class SkeletonEditing;
class SkeletonState;

// 소켓 편집의 새 명령(더하기·고른 본에 붙이기·메시 소켓 만들기와 지우기·스켈레톤으로 올리기)과 본
// 자세를 빼는 명령을 스킨 메시 편집기의 셋에 더한다. 이미 있으면 그대로다. 오류: 셋의 오류.
Result<void> DefineSkeletonCommands(ui::CommandSet& set, TextLiteral category) noexcept;

// 스킨 메시 창의 소켓과 본 명령이다(Docs/Design/MeshEditor 17.7절 7, 17.9절, 17.13절 6): 공용 편집
// 명령(Delete·Copy·Paste· Rename)과 스킨 메시 편집기 셋의 명령을 편집과 자세에 잇는다. 트리의 키와
// 메뉴, viewport의 키가 함께 쓴다. 메뉴 항목이 창보다 오래 남을 수 있어 약하게 가리킨다. UI 스레드
// 전용이다.
//
// 사용 예:
//   commands->Start({.editing = editing, .shell = &shell, .beginRename = ...});
//   if (commands->ProcessKey(key)) { return ui::KeyReply::Handled(); }
//   commands->AddTo(menu, SkeletalMeshAddSocketCommand);
class SkeletonCommands final : public EnableSharedFromThis<SkeletonCommands> {
public:
    // shell은 Start 동안만 읽지만 그 셋과 단축키는 이 요소보다 오래 산다. 셸이나 셋이 없으면 그
    // 셋의 명령이 없다(Warning).
    struct StartArgs {
        SharedPtr<SkeletonEditing> editing{};
        const EditorCommands* shell = nullptr;
        // 본에 더한 자세와 고른 것이다. 하나라도 없으면 자세의 명령은 늘 꺼진다.
        SharedPtr<SkeletonBonePose> bones{};
        SharedPtr<SkeletonState> state{};
        // 소켓이나 가상 본의 이름 칸을 연다.
        Delegate<void(const SkeletonItemRef&)> beginRename{};
    };

    explicit SkeletonCommands(Allocator& allocator) noexcept;
    ~SkeletonCommands() noexcept;

    SkeletonCommands(const SkeletonCommands&) = delete;
    SkeletonCommands& operator=(const SkeletonCommands&) = delete;

    // 오류: editing이나 beginRename이 없음 InvalidArgument, 두 번 AlreadyExists, 할당 실패.
    Result<void> Start(StartArgs&& args) noexcept;
    // 그 뒤에는 모든 명령이 꺼진다.
    void Release() noexcept;

    bool CanRun(Guid command) const noexcept;
    // 꺼진 명령이면 아무것도 하지 않는다. 실패는 편집과 자세가 알린다.
    void Run(Guid command) noexcept;
    // 키가 켜진 명령의 단축키이면 부르고 참이다.
    bool ProcessKey(const ui::KeyEvent& key) const noexcept;
    // 메뉴에 명령을 더한다. label이 비지 않으면 그 이름으로 보인다. 셋에 없는 명령이면 더하지
    // 않는다. 메뉴는 이 요소가 사는 동안만 연다.
    void AddTo(ui::MenuBuilder& menu, Guid command, const Text& label = {}) const noexcept;

private:
    Result<SharedPtr<ui::CommandList>> MakeList(StringView setName,
                                                Span<const Guid> commands) noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    // 공용 편집 명령과 스킨 메시 편집기 명령의 목록이다. 셋이 없으면 null이다.
    SharedPtr<ui::CommandList> generic_;
    SharedPtr<ui::CommandList> sockets_;
};

} // namespace rocks::editor
