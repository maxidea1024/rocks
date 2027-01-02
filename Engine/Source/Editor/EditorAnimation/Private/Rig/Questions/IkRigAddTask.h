#pragma once

#include "../IkRigActions.h"
#include "IkRigQuestion.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class IkRigEdits;
class IkRigState;

// 새 목표, 새 사슬, 반대쪽 사슬을 만드는 일이다(Docs/Design/IkRig 6.10절). 물음을 차례로 잇고,
// 모두 답한 뒤에 기록 하나로 적는다. 그래서 그만두면 아무것도 바뀌지 않는다. 묻는 동안 다시
// 부르면 아무 일도 하지 않는다. 편집의 실패는 IkRigEdits가 알린다. UI 스레드 전용이다.
//
// 사용 예(창):
//   (void)add.Start({.state = &state, .edits = &edits, .shaper = shaper, .platform = platform,
//                    .findAnchor = ..., .notify = ...});
//   add.AddGoals();                       // New IK Goal
//   add.AddChains();                      // New Retarget Chain
//   add.MirrorChains(selection.Chains()); // Mirror Chain
class IkRigAddTask final {
public:
    // state와 edits는 Release까지 산다.
    struct StartArgs {
        IkRigState* state = nullptr;
        IkRigEdits* edits = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 물음을 띄울 창 안의 요소다. 아직 없으면 null을 준다.
        Delegate<const ui::Element*()> findAnchor{};
        IkRigActions::NoticeHandler notify{};
    };

    explicit IkRigAddTask(Allocator& allocator) noexcept;

    IkRigAddTask(const IkRigAddTask&) = delete;
    IkRigAddTask& operator=(const IkRigAddTask&) = delete;

    // 오류: 재료가 모자람 InvalidArgument.
    Result<void> Start(StartArgs&& args) noexcept;
    // 열린 물음을 답 없이 닫는다. 그 뒤에는 아무 일도 하지 않는다.
    void Release() noexcept;

    // 고른 본마다 목표를 만들어 고른 솔버에 잇는다.
    void AddGoals() noexcept;
    // 고른 본에서 찾은 사슬마다 묻는다. 고른 본이 없으면 본이 빈 사슬을 한 번 묻는다.
    void AddChains() noexcept;
    // chains마다 반대쪽 본의 사슬을 묻는다.
    void MirrorChains(Span<const Name> chains) noexcept;

    bool IsAsking() const noexcept {
        return question_.IsOpen();
    }

    IkRigQuestion& Question() noexcept {
        return question_;
    }

private:
    struct GoalDraft {
        explicit GoalDraft(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        Name bone;
        // 목표를 적을 사슬이다.
        Name chain;
    };

    struct ChainDraft {
        explicit ChainDraft(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        Name start;
        Name end;
        // 끝 본에 놓인 목표다.
        Name goal;
        // 뒤집는 사슬의 끝 본에 놓인 목표다.
        Name goalLike;
        bool addsGoal = false;
        // Add 단추를 눌렀다.
        bool isAccepted = false;
    };

    // 답을 받을 함수다.
    using Step = void (IkRigAddTask::*)(int32 button) noexcept;

    bool CanStart() const noexcept;
    // 모은 것을 버린다.
    void Clear() noexcept;
    // 실패를 알리고 버린다.
    void Fail(const Result<void>& done) noexcept;
    IkRigQuestion::Answer Then(Step step) noexcept;
    // 물음을 띄울 수 없으면 버린다.
    void AskSolver(Step step) noexcept;

    // rig에 솔버가 없고 아직 더하기로 하지 않았다.
    bool NeedsSolver() const noexcept;
    Name GoalOfBone(Name bone) const noexcept;
    Text TextOf(Name name) const noexcept;

    Result<void> CollectGoals() noexcept;
    void HandleGoalSolver(int32 button) noexcept;
    void AskNextGoal() noexcept;
    void HandleAssign(int32 button) noexcept;
    Result<void> CommitGoals() noexcept;

    Result<void> CollectChains() noexcept;
    Result<void> CollectMirrors(Span<const Name> chains) noexcept;
    Result<void> AddChainDraft(Name name, Name start, Name end, Name goalLike) noexcept;
    void AskNextChain() noexcept;
    void HandleChain(int32 button) noexcept;
    void HandleChainSolver(int32 button) noexcept;
    Result<void> CommitChains() noexcept;
    // 목표가 하나뿐이어서 잇지 않은 솔버가 있으면 알린다.
    void NotifyUnlinked() const noexcept;
    void SelectAddedSolver() noexcept;
    void Notify(Text&& text) const noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    Array<GoalDraft> goals_;
    Array<ChainDraft> chains_;
    // 지금 묻는 줄이다.
    usize index_ = 0;
    TypeId newSolver_{};
    bool isMirror_ = false;
    // 물음의 답이 위의 것을 쓰므로 먼저 부서진다.
    IkRigQuestion question_;
};

} // namespace rocks::editor
