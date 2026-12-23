#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/InstancedStruct.h>
#include <StateTree/Execution/StateTreeActiveListener.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeInstanceAnchor.h>
#include <StateTree/Execution/StateTreeScheduledTick.h>
#include <StateTree/Execution/StateTreeScheduledTickHandle.h>
#include <StateTree/StateTreeTypes.h>
#include <Tags/Tag.h>

namespace rocks {

namespace tags {
class TagDictionary;
} // namespace tags

class StateTreeObjectAccess;
struct StateTreeDelegateDispatcher;

// 간직했다가 노드 콜백 밖에서 쓰는 실행 문맥이다(UE FStateTreeWeakExecutionContext —
// Docs/Design/StateTree 9.13절). StateTreeExecutionContext::MakeWeakExecutionContext가 지금
// 콜백 중인 노드를 기억해 만든다. 비동기 일이 끝났을 때 그 노드가 아직 돌고 있으면 이어 간다.
// 복사할 수 있고 할당하지 않는다.
//
// 사용 예:
//   // task EnterState 안이다.
//   request.onFinished = [weak = context.MakeWeakExecutionContext()]() noexcept {
//       // task가 이미 나갔으면 거짓이고 아무 일도 하지 않는다.
//       static_cast<void>(weak.FinishTask(StateTreeFinishTaskType::Succeeded));
//   };
//
//   // instance를 쓰는 등 여러 일을 한꺼번에 한다.
//   weak.Run([&](StateTreeExecutionContext& now) noexcept {
//       auto* instance = now.InstanceDataAs<LoadInstance>(*now.CurrentNode());
//       instance->count = count;
//       now.BroadcastDelegate(instance->onLoaded);
//   });
//
// 수명: instance data의 allocator와, 문맥이 받은 태그 사전·객체 접근보다 오래 살면 안 된다.
// instance data 자신은 먼저 사라져도 된다(무효가 된다). 스레드: instance data를 가진 쪽 스레드
// 전용이다. 다른 스레드의 일은 그 스레드로 넘긴 뒤 부른다.
class ROCKS_STATETREE_API StateTreeWeakExecutionContext {
public:
    // 무효인 문맥이다.
    StateTreeWeakExecutionContext() noexcept = default;

    // instance data가 살아 있고, 노드에서 만들었으면 같은 실행의 그 상태가 활성이며 노드가
    // 들어가기를 받고 나가지 않았는지다. 유지 전환(Sustained)으로 나갔다 다시 들어온 노드는 같은
    // 상태이므로 앞에서 만든 문맥도 다시 유효하다. 앞의 비동기 일을 구별하려면 ExitState에서
    // 취소한다.
    bool IsValid() const noexcept;

    // 유효하면 기억한 노드·상태를 "지금 노드·지금 상태"로 둔 실행 문맥으로 call(context)를 바로
    // 부르고 참이다. 무효면 부르지 않고 거짓이다. 노드 콜백 안에서 할 수 있는 일을 할 수 있다.
    // 다른 점: 문맥 data는 비어 있고 외부 data는 읽을 수 없으며(Fatal), Start·Tick은 거부하고,
    // Stop은 다음 Tick(갱신 중이면 그 갱신의 끝)이 처리한다. TriggerTransitions 안에서 부른
    // Run의 전환 요청도 바로 판정하지 않고 다음 판정이 본다. condition·consideration·함수에서
    // 만들었으면 그 instance는 이미 없다(InstanceDataOf가 nullptr). 자식을 고르려고 점수를 매기는
    // consideration은 그 상태가 이미 활성일 때만 유효한 문맥을 만든다(10.3절). 받은 문맥은 call이
    // 끝날 때까지만 쓰고, call 안에서 instance data를 Reset하거나 없애지 않는다.
    template <class Call>
    bool Run(Call&& call) const noexcept {
        using Target = RemoveReferenceT<Call>;
        return RunTarget([](StateTreeExecutionContext& context,
                            void* target) noexcept { (*static_cast<Target*>(target))(context); },
                         const_cast<void*>(static_cast<const void*>(&call)));
    }

    // 한 가지 일만 할 때의 Run이다. 무효면 거짓이다. 뜻은 StateTreeExecutionContext의 같은 이름과
    // 같다. BroadcastDelegate는 노드에서 만들지 않았어도 거짓이고, SendEvent·
    // UpdateScheduledTickRequest는 그 함수의 결과가 거짓이어도 거짓이다.
    bool SendEvent(tags::Tag tag, InstancedStruct<> payload = {}, Name origin = {}) const noexcept;
    bool RequestTransition(
        StateTreeStateHandle target,
        StateTreeTransitionPriority priority = StateTreeTransitionPriority::Normal,
        StateTreeSelectionFallback fallback = StateTreeSelectionFallback::None) const noexcept;
    bool BroadcastDelegate(const StateTreeDelegateDispatcher& dispatcher) const noexcept;
    bool UnbindDelegate(const StateTreeDelegateListener& listener) const noexcept;
    bool UpdateScheduledTickRequest(StateTreeScheduledTickHandle handle,
                                    StateTreeScheduledTick tick) const noexcept;

    // 기억한 task를 끝낸다. 상태가 끝나면 다음 Tick이 완료 전환을 처리한다. 무효이거나 task에서
    // 만든 문맥이 아니면 거짓이다.
    bool FinishTask(StateTreeFinishTaskType type) const noexcept;

    // 기억한 노드로 콜백을 묶는다. 오류: 무효이거나 노드에서 만들지 않음 NotReady, 할당 실패
    // OutOfMemory.
    Result<void> BindDelegate(const StateTreeDelegateListener& listener,
                              StateTreeDelegateCallback callback) const noexcept;

private:
    friend class StateTreeExecutionContext;

    using RunFunction = void (*)(StateTreeExecutionContext& context, void* target) noexcept;

    // 기억한 노드가 아직 도는지다(노드 밖에서 만들었으면 참).
    bool IsNodeActive(const StateTreeInstanceData& data) const noexcept;
    bool RunTarget(RunFunction function, void* target) const noexcept;

    WeakPtr<StateTreeInstanceAnchor> anchor_;
    const tags::TagDictionary* tags_ = nullptr;
    const StateTreeObjectAccess* objects_ = nullptr;
    // 만든 실행의 번호다(0은 노드 밖에서 만들었다).
    uint32 executionId_ = 0;
    // 노드가 속한 활성 상태의 id다(전역 노드는 0).
    uint32 stateId_ = 0;
    // 노드의 실행 tree id다(노드 밖에서 만들었으면 0).
    uint32 treeId_ = 0;
    StateTreeIndex16 node_;
};

} // namespace rocks
