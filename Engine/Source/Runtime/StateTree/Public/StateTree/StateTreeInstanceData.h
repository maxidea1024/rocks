#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/PropertyBag.h>
#include <StateTree/Execution/StateTreeActiveListeners.h>
#include <StateTree/Execution/StateTreeDelayedTransition.h>
#include <StateTree/Execution/StateTreeEventQueue.h>
#include <StateTree/Execution/StateTreeExecutionState.h>
#include <StateTree/StateTreeInstanceValue.h>
#include <StateTree/StateTreeTemplate.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// StateTree 실행 상태다(UE FStateTreeInstanceData — Docs/Design/StateTree 3.8·4.3절). 컴포넌트가
// 가지고 StateTreeExecutionContext가 빌려 실행한다. template, 실행 상태(frame 하나), 전역 자리,
// 활성 자리, condition 평가 범위 버퍼를 가진다. 자리 값은 StateTreeDataHandle로 읽는다.
//
// 사용 예:
//   StateTreeInstanceData data(allocator);
//   if (auto made = data.Initialize(templ); !made) { return made; }
//   StateTreeExecutionContext(data).Start();
//   auto* value = static_cast<MyInstance*>(data.GetMutable(node.InstanceDataHandle()));
//
// 스레드: 가진 쪽 스레드 전용이다.
class ROCKS_STATETREE_API StateTreeInstanceData {
public:
    explicit StateTreeInstanceData(Allocator& allocator) noexcept;
    ~StateTreeInstanceData() noexcept;
    StateTreeInstanceData(const StateTreeInstanceData&) = delete;
    StateTreeInstanceData& operator=(const StateTreeInstanceData&) = delete;

    // templ을 쥐고 실행 상태를 초기값으로 둔다(앞 상태는 먼저 Reset한다). 자리는 Start가
    // 만든다(SRD25). 오류: 빈 templ InvalidArgument.
    Result<void> Initialize(SharedPtr<const StateTreeTemplate> templ) noexcept;

    // 모든 자리를 소멸하고 template을 놓는다. 실행 중(노드 콜백 안)에 부르면 안 된다.
    void Reset() noexcept;

    const StateTreeTemplate* Template() const noexcept {
        return template_.Get();
    }

    // 실행 상태다(StateTreeExecutionContext가 바꾼다).
    const StateTreeExecutionState& ExecutionState() const noexcept {
        return state_;
    }

    // 이 실행의 전역 매개변수다(Start가 채우고 Stop이 비운다 — Docs/Design/StateTree 8.5절).
    // 스스로 끝난 tree와 frame을 만들기 전에 실패한 Start의 값은 다음 Start·Stop까지 남는다.
    // 바꾸기는 StateTreeExecutionContext::SetGlobalParameters다.
    const PropertyBag& GlobalParameters() const noexcept {
        return globalParameters_;
    }

    // 처리를 기다리는 event다(9.5절 — Start·Stop과 전환 판정이 비운다). 보내기는
    // StateTreeExecutionContext::SendEvent다.
    const StateTreeEventQueue& Events() const noexcept {
        return events_;
    }

    // 시간이 지나기를 기다리는 전환이다(넣은 순서 — 9.11절). 전환을 가진 상태가 활성에서 빠지면
    // 사라진다. Start·Stop·Tick 전까지만 유효하다.
    Span<const StateTreeDelayedTransition> DelayedTransitions() const noexcept {
        return delayedTransitions_.View();
    }

    // 전역 자리 수다(frame이 없으면 0).
    usize GlobalSlotCount() const noexcept {
        return globals_.Size();
    }

    // 활성 자리 수다(활성 상태들의 매개변수 + task 자리).
    usize ActiveSlotCount() const noexcept {
        return slots_.Size();
    }

    // handle 자리의 값이다(GlobalInstanceData·ActiveInstanceData·StateParameterData — 활성
    // 자리는 handle 상태가 활성일 때만. 다른 종류·범위 밖·무효·instance 없는 자리는 nullptr).
    void* GetMutable(StateTreeDataHandle handle) noexcept;

    // handle 자리 값의 형식이다(없으면 빈 TypeId).
    TypeId TypeOf(StateTreeDataHandle handle) const noexcept;

private:
    friend class StateTreeExecutionContext;
    friend class StateTreeExecutionCore;

    const StateTreeInstanceValue* Slot(StateTreeDataHandle handle) const noexcept;

    // root를 뿌리로 frame을 만든다(전역 자리 기본값 복사·평가 범위 버퍼 — 4.5절 4b). 실패하면 만든
    // 것을 소멸하고 frame이 없는 채로 남는다.
    Result<void> CreateFrame(StateTreeStateHandle root) noexcept;

    // 활성·전역 자리와 평가 범위 버퍼를 소멸하고 frame을 없앤다(실행 상태의 다른 칸은 둔다).
    void DestroyFrame() noexcept;

    // frame·전역 매개변수·event·지연 전환을 없애고 실행 상태를 초기값으로 되돌린다(template은
    // 둔다).
    void ResetExecution() noexcept;

    Allocator& allocator_;
    SharedPtr<const StateTreeTemplate> template_;
    StateTreeExecutionState state_;
    PropertyBag globalParameters_;
    StateTreeEventQueue events_;
    Array<StateTreeDelayedTransition> delayedTransitions_;
    // 노드가 묶은 delegate 콜백이다(9.12절).
    StateTreeActiveListeners listeners_;
    // OnDelegate 전환이 볼 dispatcher 번호다. 앞 processingBroadcasts_개는 지금 판정이 보는 것이고
    // 그 뒤는 다음 판정이 볼 것이다. frame이 두 몫의 자리를 잡아 둔다.
    Array<StateTreeIndex16> broadcasts_;
    usize processingBroadcasts_ = 0;
    Array<StateTreeInstanceValue> globals_;
    // 활성 자리다(번호 = 활성 자리 번호 — 활성 경로 자리는 0부터 연속, 3.8절).
    Array<StateTreeInstanceValue> slots_;
    // condition 평가 범위 instance 버퍼다(template 최대 요구 — SRD27, 요구가 0이면 nullptr).
    void* evaluationScope_ = nullptr;
    // 평가 범위 버퍼를 목록 하나가 쓰는 중이다(겹쳐 쓰면 Fatal — 4.3절).
    bool evaluationScopeInUse_ = false;
    // 외부 data 수집기를 부르는 중이다(그 안에서 이 data로 Start·Stop·Tick을 부르면 Error —
    // Docs/Design/StateTree 6.6절 5).
    bool collectingExternalData_ = false;
};

} // namespace rocks
