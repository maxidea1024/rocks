#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeInstance.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <GameplayStateTree/BehaviorTree/BtStateTreeSetup.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <Object/ObjectHandle.h>
#include <StateTree/Execution/StateTreeTickScheduler.h>
#include <StateTree/StateTreeInstanceData.h>
#include <StateTree/StateTreeTypes.h>
#include <Tags/Tag.h>

namespace rocks {

class BehaviorTreeComponent;
class StateTreeActorContext;
class StateTreeExecutionContext;

// behavior tree task 하나가 돌리는 StateTree 실행이다(Docs/Design/StateTree 12.9절).
class BtStateTreeRun final : public BtNodeInstance, private StateTreeTickScheduler {
public:
    explicit BtStateTreeRun(Allocator& allocator) noexcept;

    // 다음 Start가 쓸 tree다. 도는 것은 그대로 둔다.
    void SetNext(SharedPtr<const BtStateTreeSetup> setup) noexcept;

    // 다음 Start가 쓸 tree가 있는지다.
    bool HasTree() const noexcept {
        return next_ && next_->templ;
    }

    // 다음 Start가 쓸 tree의 이름이다. 없으면 "None"이다.
    StringView NextTreeName() const noexcept;

    // 도는 tree의 이름이다. 도는 중이 아니면 NextTreeName이다.
    StringView TreeName() const noexcept;

    // 다음 Tick에 도는 것을 멈추고 SetNext의 tree를 시작한다.
    void RestartOnTick() noexcept {
        restartsOnTick_ = true;
    }

    bool RestartsOnTick() const noexcept {
        return restartsOnTick_;
    }

    // 처음부터 시작한다. HasTree일 때만 부른다. 못 하면 로그 뒤 Failed다. 노드가 그 안에서 Stop을
    // 불렀으면 이미 멈췄고 Unset이다.
    StateTreeRunStatus Start(BehaviorTreeComponent& brain, const tags::Tag& tag) noexcept;

    // 이어서 돌린다. 도는 중이 아니면 Failed, 노드가 그 안에서 Stop을 불렀으면 Unset이다.
    StateTreeRunStatus Tick(BehaviorTreeComponent& brain, float deltaSeconds) noexcept;

    // 다음 Tick까지의 시간(초)이다.
    float NextInterval(BehaviorTreeComponent& brain) const noexcept;

    // 멈춘다. tree의 노드가 일하는 중이면 그 일이 끝날 때 멈추고, 그때까지 self를 쥔다.
    void Stop(BehaviorTreeComponent& brain, const SharedPtr<BtStateTreeRun>& self) noexcept;

private:
    // 간격마다 돌므로 깨울 일이 없다.
    void ScheduleNextTick(StateTreeTickReason) noexcept override {
    }

    void OnExternalRunFinished() noexcept override;

    bool IsRunning() const noexcept {
        return data_.ExecutionState().treeRunStatus == StateTreeRunStatus::Running;
    }

    // 실행 data를 next_로 준비한다. 실패는 Error 뒤 거짓이다.
    bool Prepare(BehaviorTreeComponent& brain) noexcept;
    // 문맥 data를 채운다. 필수인 것이 모두 있으면 참이다.
    bool Apply(BehaviorTreeComponent& brain, StateTreeActorContext& actor,
               StateTreeExecutionContext& context, bool logErrors) noexcept;
    // 상태를 나간다. 부르는 쪽이 자신을 쥔다. 나가는 노드가 task를 끝냈으면 거짓이다.
    bool StopNow(BehaviorTreeComponent& brain) noexcept;
    // 미룬 Stop을 처리한다. 미룬 것이 없으면 거짓이다.
    bool FinishPendingStop(BehaviorTreeComponent& brain) noexcept;
    // 나가지 못한 실행을 콜백 없이 버린다.
    void Discard() noexcept;

    Allocator& allocator_;
    SharedPtr<const BtStateTreeSetup> next_;
    // data_가 준비된 것이다.
    SharedPtr<const BtStateTreeSetup> current_;
    // data_의 약한 문맥이 빌려 쓰므로 data_보다 오래 산다.
    UniquePtr<StateTreeWorldAccess> access_;
    StateTreeInstanceData data_;
    ObjectHandle brain_;
    tags::Tag tag_;
    // 마지막 갱신이 움직이던 Actor다. Pawn을 놓은 뒤에도 그것으로 나간다.
    ObjectHandle controlledActor_;
    // 노드의 일이 끝나면 멈춘다. 그때까지 자신을 살려 둔다.
    SharedPtr<BtStateTreeRun> pendingStop_;
    // data_에 건 관찰자의 번호다(StateTreeDebugSubsystem::Attach).
    uint64 debugListeners_ = 0;
    bool restartsOnTick_ = false;
};

} // namespace rocks
